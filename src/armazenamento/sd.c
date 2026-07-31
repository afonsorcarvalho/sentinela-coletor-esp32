#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "driver/sdspi_host.h"
#include "driver/spi_common.h"
#include "esp_log.h"
#include "esp_vfs_fat.h"
#include "sd_protocol_defs.h"   /* MMC_APP_CMD; nao vem pelo sdmmc_cmd.h */
#include "sdmmc_cmd.h"

#include "armazenamento/sd.h"
#include "ui/ui.h"

static const char *TAG = "sd";

/* Slot TF da placa (wiki Waveshare, "TF Card Interface"). O CS nao esta aqui
 * porque nao e um GPIO: e o EXIO4 do CH422G. */
#define PINO_MOSI 11
#define PINO_SCK  12
#define PINO_MISO 13

#define HOST_SPI SPI2_HOST

static sdmmc_card_t *cartao;
static int montado;
static unsigned geracao;

/*
 * Trava do barramento, para quando houver mais do que uma tarefa a tocar no
 * cartao (a coleta escreve o arquivo, o servidor de ficheiros le).
 *
 * PORQUE existe, se o FatFs ja se protege: com FF_FS_REENTRANT=1 o IDF
 * serializa quem passa pela API de ficheiros, e so essa. O armazenamento_
 * reavaliar fala sdmmc POR FORA do FatFs — o CMD13 da sonda e a escada de
 * montagem — e nada no FatFs sabe que isso esta a acontecer. O que se estraga
 * ai e o CS: ele nao viaja no SPI, e uma escrita I2C separada feita ANTES e
 * DEPOIS de cada comando SD (ver transaccao_com_cs). Uma sonda no meio de uma
 * leitura de ficheiro desmarca o cartao a meio do comando da outra tarefa. Nao
 * e micro-optimizacao ao contrario: e a diferenca entre o download servir os
 * bytes certos e o arquivo do dia perder uma linha que ja foi assinada.
 *
 * ORDEM DAS TRAVAS — a regra que nao se pode partir: esta trava e FOLHA. Toma-se
 * SO no transaccao_com_cs, que e o degrau mais baixo, e nunca a volta de uma
 * chamada de ficheiros. Motivo: todas as funcoes do FatFs (f_read, f_open,
 * f_close, f_getfree) seguram a trava do VOLUME durante o disk_read/disk_write,
 * portanto quem le um ficheiro ja segura o volume e so depois pede esta. Se
 * alguem aqui tomasse esta primeiro e chamasse fopen/fclose a seguir — o corpo
 * inteiro do reavaliar, por exemplo, que fecha ficheiros nos ganchos — as duas
 * ordens cruzavam-se. Nao ficava preso para sempre, e o que acontece de verdade
 * e pior de diagnosticar: o lado do FatFs desiste ao fim do FF_FS_TIMEOUT
 * (CONFIG_FATFS_TIMEOUT_MS = 10 s, sdkconfig.coletor:1377) e devolve
 * FR_TIMEOUT, enquanto este lado
 * espera com portMAX_DELAY. Da uma paragem de 10 s e uma linha do arquivo do
 * dia perdida em cada colisao. E folha; que assim continue.
 *
 * NAO recursiva de proposito, sendo folha: so ha uma sequencia para aninhar, o
 * par CMD55+ACMD, e essa resolve-se saltando o take de quem ja tem a trava e
 * nao tornando a trava recursiva (ver PAR CMD55+ACMD abaixo). Fora dela, quem
 * aninhar encrava aqui em vez de passar em silencio — o que ja seria a segunda
 * trava a encravar, porque o proprio sdspi_host_do_transaction segura um
 * _lock_t nao recursivo durante o corpo inteiro (sdspi_transaction.c:98 e :183,
 * _lock_acquire em newlib/locks.c:155), portanto uma transaccao dentro de outra
 * parava no IDF antes de chegar aqui.
 */
static SemaphoreHandle_t trava;

/*
 * Quem tem um par CMD55+ACMD a meio — e portanto ja tem a trava na mao. NULL
 * quando nao ha par aberto, que e o estado esmagadoramente comum. Ver PAR
 * CMD55+ACMD, abaixo.
 */
static TaskHandle_t dono_do_par;

/* Dois: a coleta e o servidor de ficheiros. Sobe quando aparecer um terceiro
 * dono — o ramo de excesso abaixo existe para ser alcancavel, nao para enfeitar. */
#define MAX_GANCHOS 2
static void (*ganchos[MAX_GANCHOS])(void);
static size_t n_ganchos;

void armazenamento_ao_desmontar(void (*cb)(void)) {
    if (n_ganchos >= MAX_GANCHOS) {
        ESP_LOGE(TAG, "ganchos de desmontagem cheios; %p fica de fora", (void *)cb);
        return;
    }
    /* Os dois stores separados, e nesta ordem: o leitor corre NOUTRA tarefa
     * (reavaliar) e sem isto o compilador pode publicar o n_ganchos antes do
     * ponteiro, deixando-o chamar uma entrada ainda vazia. Registar no arranque
     * — ver o contrato no sd.h — torna isto quase teorico; "quase" nao chega
     * para o custo, que e uma linha. */
    ganchos[n_ganchos] = cb;
    n_ganchos++;
}

/*
 * O sdspi do IDF so sabe baixar um GPIO para seleccionar o cartao, e aqui o CS
 * vive atras de um I2C. O sdmmc_host_t expoe do_transaction precisamente para
 * este caso: embrulha-se a transaccao inteira entre as duas escritas do
 * expansor. Custa ~100 us por comando SD, que se amortiza em transferencias
 * multi-sector.
 *
 * ponytail: sendo o cartao o unico dispositivo do barramento SPI, ha a hipotese
 * de deixar o CS permanentemente baixo e poupar as duas escritas. Nao foi feito
 * porque alguns cartoes precisam de ver o CS subir para libertar o estado de
 * ocupado, e uma falha intermitente na escrita da prova custa mais do que os
 * microssegundos poupados. Se o debito vier a incomodar, e aqui que se mexe.
 *
 * PAR CMD55+ACMD — a unica excepcao ao "uma trava por comando".
 *
 * O cartao tem comandos de aplicacao cujos numeros chocam com os normais. O
 * CMD55 anuncia "o proximo e de aplicacao" e o cartao guarda esse estado
 * durante exactamente UM comando: o par e indivisivel. Mas o IDF emite-o em
 * duas chamadas separadas a sdmmc_send_cmd (sdmmc_cmd.c:47 e :56, dentro do
 * sdmmc_send_app_cmd de :40), logo duas passagens por aqui — e a trava, sendo
 * por comando, largava no meio. Desde a T12 ha duas tarefas a emitir comandos
 * (coleta.c:739, prio 3; ftpd.c:783, prio 2), nenhuma fixada a um nucleo, ou
 * seja no S3 correm mesmo em paralelo. Um comando da outra tarefa a cair no
 * buraco e o cartao trata-o como o comando de aplicacao, e a ACMD verdadeira
 * chega orfa; em espelho, o s_app_cmd do driver (sdspi_transaction.c:19,
 * escrito em :179 e lido em :121-146 para escolher o formato da resposta) fica
 * trocado e as duas respostas saem mal descodificadas. Nao e so na montagem: a
 * ACMD22 e emitida em sdmmc_cmd.c:433, a partir do ramo de ERRO da escrita
 * multi-bloco (sdmmc_cmd.c:528-536, com o :532 a mostrar que o ramo tambem se
 * percorre em SPI) — isto e, precisamente quando se esta a apurar o que se
 * perdeu de uma linha ja assinada.
 *
 * A cura nao e uma fila nem travar por fora — travar por fora invertia a ordem
 * contra o volume do FatFs (ver ORDEM DAS TRAVAS). E a trava reconhecer que a
 * sequencia e uma so transaccao: depois de um CMD55 que passou, nao se larga.
 *
 * PORQUE o dono e um TaskHandle_t e nao um mero "ha par aberto": com um
 * sinalizador global, a OUTRA tarefa tambem o via ligado, saltava o take, e
 * entrava no barramento sem trava nenhuma — pior do que o defeito que isto
 * corrige. Comparando com o handle de quem chama, so o dono do par passa; outra
 * tarefa bloqueia como sempre, e qualquer outro aninhamento (que continua
 * proibido) encrava alto em vez de passar em silencio.
 *
 * Sem volatile e sem atomico, de proposito: so o dono escreve isto, e sempre
 * com a trava na mao; e o unico valor que altera a decisao de quem le e o
 * handle do proprio leitor, que mais ninguem consegue la escrever. Um volatile
 * nao acrescentava nada.
 *
 * O par NAO pode ficar aberto — verificado no IDF instalado, nao suposto. Entre
 * os dois comandos o sdmmc_send_app_cmd tem uma unica saida antecipada, o CMD55
 * falhar (sdmmc_cmd.c:48); ai err != ESP_OK e larga-se aqui. A outra guarda, a
 * do bit APP_CMD (sdmmc_cmd.c:52), esta atras de !host_is_spi e nos somos SPI.
 * E o nosso err == ESP_OK cobre mesmo o que o IDF ve: o sdmmc_send_cmd devolve
 * cmd->error quando a transaccao passa (sdmmc_cmd.c:37) e o caminho SPI nunca
 * escreve esse campo, que nasce a zero no initializer de :42. Por fim, o CMD55
 * so nasce naquele sitio: em todo o IDF, MMC_APP_CMD so e emitido em
 * sdmmc_cmd.c:43 (os outros dois usos — sdspi_transaction.c:179 e
 * sdmmc_transaction.c:177 — sao os drivers a LER o opcode).
 *
 * E se um IDF futuro acrescentar essa saida, o que se parte NAO e o barramento.
 * A guarda aqui em baixo e, caracter a caracter, a mesma que o driver usa para
 * o seu s_app_cmd (sdspi_transaction.c:178-179), calculada do mesmo ret. O
 * invariante nao depende entao do fluxo do sdmmc_cmd.c nenhum: trava na mao
 * <=> s_app_cmd verdadeiro. Um par partido a meio deixa os dois presos juntos —
 * encravamento visivel, nunca barramento sem trava. E isso que sustenta a
 * decisao de nao haver salvaguarda: a degradacao e sempre para a falha
 * barulhenta, e a primeira linha a rever num salto de IDF e o
 * sdmmc_send_app_cmd.
 *
 * NAO "resolver" isto largando a trava noutro sitio — na remontagem, por
 * exemplo. Um give de FreeRTOS E roubavel: o queue.c poe o xMutexHolder a NULL
 * incondicionalmente (queue.c:2469-2470) e os asserts do xQueueGenericSend
 * (queue.c:936-938) nao olham ao detentor — so o xSemaphoreGiveRecursive olha.
 * Escrever-se, escrevia-se; e era exactamente a corrupcao que este ficheiro
 * corrige, porque arrancava a trava a uma tarefa a meio de uma transaccao. Fica
 * dito porque a afirmacao facil ("so o detentor larga") e falsa, e quem a for
 * testar sem ler isto conclui que a salvaguarda e segura de acrescentar.
 */
static esp_err_t transaccao_com_cs(int slot, sdmmc_command_t *cmd) {
    /* So pegar se ainda nao a tivermos: o mutex nao e recursivo, e no segundo
     * comando do par ela ja e nossa. */
    if (dono_do_par != xTaskGetCurrentTaskHandle()) {
        xSemaphoreTake(trava, portMAX_DELAY);
    }

    ui_exio_sd_cs(1);
    esp_err_t err = sdspi_host_do_transaction(slot, cmd);
    ui_exio_sd_cs(0);

    if (cmd->opcode == MMC_APP_CMD && err == ESP_OK) {
        /* Metade de um par. Sair sem largar; larga o comando de aplicacao que
         * vem a seguir, seja qual for o resultado dele. */
        dono_do_par = xTaskGetCurrentTaskHandle();
        return err;
    }
    dono_do_par = NULL;
    xSemaphoreGive(trava);
    return err;
}

/*
 * Montar nao prova que escreve. Um cartao com sectores gastos monta e falha na
 * primeira gravacao, e nesse caso e melhor saber ao arranque do que descobrir
 * quando houver uma leitura para guardar.
 */
static int autoteste_escrita(void) {
    const char *caminho = SD_PONTO_MONTAGEM "/.autoteste.tmp";
    const char *marca = "SD_OK";
    char lido[16] = {0};

    FILE *f = fopen(caminho, "w");
    if (!f) { ESP_LOGE(TAG, "autoteste: nao abriu para escrita"); return -1; }
    size_t escritos = fwrite(marca, 1, strlen(marca), f);
    fclose(f);
    if (escritos != strlen(marca)) { ESP_LOGE(TAG, "autoteste: escrita curta"); return -1; }

    f = fopen(caminho, "r");
    if (!f) { ESP_LOGE(TAG, "autoteste: nao releu"); return -1; }
    size_t lidos = fread(lido, 1, sizeof lido - 1, f);
    fclose(f);
    remove(caminho);

    if (lidos != strlen(marca) || strcmp(lido, marca) != 0) {
        ESP_LOGE(TAG, "autoteste: leu de volta \"%s\"", lido);
        return -1;
    }
    return 0;
}

int armazenamento_montar_sd(void) {
    /* Antes de tudo, e nao ao fim: a propria montagem ja emite comandos SD, e o
     * transaccao_com_cs conta com a trava criada. Sem ela nao se monta — servir
     * o cartao sem serializar o barramento e pior do que nao o ter. Esta e a
     * unica porta de entrada do modulo que faz comandos SD sem ser por aqui. */
    if (!trava) trava = xSemaphoreCreateMutex();
    if (!trava) { ESP_LOGE(TAG, "sem memoria para a trava do cartao"); return -1; }

    if (montado) return 0;

    spi_bus_config_t bus = {
        .mosi_io_num = PINO_MOSI,
        .miso_io_num = PINO_MISO,
        .sclk_io_num = PINO_SCK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = 4096,
    };
    esp_err_t err = spi_bus_initialize(HOST_SPI, &bus, SPI_DMA_CH_AUTO);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(TAG, "spi_bus_initialize: %s", esp_err_to_name(err));
        return -1;
    }

    sdspi_device_config_t dev = SDSPI_DEVICE_CONFIG_DEFAULT();
    dev.host_id = HOST_SPI;
    dev.gpio_cs = SDSPI_SLOT_NO_CS;   /* ninguem mexe no CS por hardware */
    dev.gpio_cd = SDSPI_SLOT_NO_CD;
    dev.gpio_wp = SDSPI_SLOT_NO_WP;

    esp_vfs_fat_mount_config_t mcfg = {
        .format_if_mount_failed = false,  /* ver o cabecalho do .h */
        .max_files = 5,
        .allocation_unit_size = 16 * 1024,
    };

    /* Escada de frequencias: cartoes velhos ou fios longos nao aguentam o topo,
     * e o modo de falha e nao montar de todo. Desce-se ate montar. */
    static const int KHZ[] = {20000, 10000, 4000, 400};
    for (size_t i = 0; i < sizeof KHZ / sizeof KHZ[0]; i++) {
        sdmmc_host_t host = SDSPI_HOST_DEFAULT();
        host.slot = HOST_SPI;
        host.max_freq_khz = KHZ[i];
        host.do_transaction = &transaccao_com_cs;

        err = esp_vfs_fat_sdspi_mount(SD_PONTO_MONTAGEM, &host, &dev, &mcfg, &cartao);
        if (err == ESP_OK) {
            ESP_LOGI(TAG, "montado a %d kHz", KHZ[i]);
            break;
        }
        ESP_LOGW(TAG, "montagem a %d kHz falhou: %s", KHZ[i], esp_err_to_name(err));
    }

    if (err != ESP_OK) {
        /* O erro 13 do FatFs chega aqui como ESP_FAIL e e quase sempre tabela de
         * particoes GPT — o FatFs do IDF quer MBR. Vale a pena dize-lo, senao o
         * proximo a ver isto vai desconfiar do cartao. */
        ESP_LOGE(TAG, "cartao nao montou. Verificar FAT32 e tabela MBR (nao GPT).");
        return -1;
    }

    if (autoteste_escrita() != 0) {
        ESP_LOGE(TAG, "montou mas nao escreve; a desmontar");
        esp_vfs_fat_sdcard_unmount(SD_PONTO_MONTAGEM, cartao);
        cartao = NULL;
        return -1;
    }

    montado = 1;
    /* Sobe a CADA montagem, e so aqui. E o que permite a quem abre ficheiros
     * distinguir "o cartao que eu tinha" de "um cartao montado agora" sem
     * guardar um flag que alguem tenha de vir limpar — ver o sd.h. */
    geracao++;
    sdmmc_card_print_info(stdout, cartao);
    return 0;
}

int armazenamento_montado(void) { return montado; }

unsigned armazenamento_geracao(void) { return geracao; }

int armazenamento_espaco_kb(unsigned long *livre_kb, unsigned long *total_kb) {
    if (!montado) return -1;
    uint64_t total_bytes = 0, livre_bytes = 0;
    /* Sem trava nossa de proposito: isto e f_getfree, e o FatFs ja segura o
     * volume por dentro. Ver a ORDEM DAS TRAVAS no topo. */
    if (esp_vfs_fat_info(SD_PONTO_MONTAGEM, &total_bytes, &livre_bytes) != ESP_OK) return -1;
    if (total_kb) *total_kb = (unsigned long)(total_bytes / 1024);
    if (livre_kb) *livre_kb = (unsigned long)(livre_bytes / 1024);
    return 0;
}

int armazenamento_anexar_linha(const char *caminho, const char *linha) {
    if (!montado) return -1;

    /* Sem trava nossa de proposito: cada chamada destas entra no FatFs, que ja
     * serializa o volume, e o barramento fica protegido em baixo pelo
     * transaccao_com_cs. Travar aqui em volta invertia a ordem e prendia as duas
     * tarefas — ver a ORDEM DAS TRAVAS no topo. */
    FILE *f = fopen(caminho, "a");
    if (!f) return -1;

    int falhou = (fprintf(f, "%s\n", linha) < 0);

    /* fflush leva ao VFS, fsync leva ao cartao. Sem o segundo a linha pode
     * viver so na cache do FatFs, e o contrato exige flush por linha. */
    if (!falhou && fflush(f) != 0) falhou = 1;
    if (!falhou && fsync(fileno(f)) != 0) falhou = 1;

    fclose(f);
    return falhou ? -1 : 0;
}

/*
 * Duas perguntas diferentes, com custos diferentes:
 *
 * - Saiu? O CMD13 do sdmmc_get_status devolve erro se ninguem responde. Nao
 *   monta nada nem abre ficheiros — e a pergunta barata, e a que se faz no caso
 *   comum (cartao presente).
 * - Entrou? So tentando montar. Nao ha pino de deteccao nesta placa (ver
 *   HARDWARE.md §6: so MOSI/SCK/MISO e o CS), portanto nao ha alternativa.
 *
 * Quando a T8 escrever a cada leitura, a remocao passa a ser detectada de graca
 * pela escrita a falhar, que e o instante que interessa. Esta sonda fica so para
 * a insercao.
 */
int armazenamento_reavaliar(void) {
    int antes = montado;

    /* Nao se trava o corpo inteiro, por muito que apeteca: ele fecha ficheiros
     * (os ganchos) e desmonta, ou seja chama o FatFs, e travar por cima disso
     * inverte a ordem contra quem esta a ler — ver ORDEM DAS TRAVAS no topo. Os
     * comandos SD que isto emite, o CMD13 e a escada de montagem, vao todos
     * parar ao transaccao_com_cs, portanto saem serializados UM A UM.
     *
     * Um a um, com uma excepcao que conta como um: o par CMD55+ACMD do
     * sdmmc_send_app_cmd (sdmmc_cmd.c:40) sai daqui indivisivel, porque a trava
     * o reconhece e nao larga no meio dele — ver PAR CMD55+ACMD, junto ao
     * transaccao_com_cs. Fecha-se la em baixo e nao aqui: a chamada e interna ao
     * IDF, e agarra-la por fora obrigava a travar por cima do FatFs, que e a
     * ordem proibida.
     *
     * O que fica por travar e a JANELA: outra tarefa pode entrar num ficheiro
     * entre a sonda e o desmontar. Nao e a trava que resolve isso — sao os
     * ganchos, que correm antes do unmount para os donos largarem o que tiverem
     * aberto. */
    if (montado) {
        if (sdmmc_get_status(cartao) != ESP_OK) {
            ESP_LOGW(TAG, "cartao deixou de responder — desmontado");
            /* Desmontar de verdade: deixar o VFS montado sobre um cartao que ja
             * la nao esta faz a escrita seguinte bloquear em vez de falhar.
             *
             * Nao bloqueia aqui, apesar de o cartao ja nao responder: por dentro
             * isto e f_mount(0), que descarta o objecto de filesystem sem tocar
             * no disco, mais a libertacao do dispositivo SPI. Zero comandos SD.
             * O preco e a janela suja do FatFs ser deitada fora em vez de
             * escrita — que e exactamente o que se quer com o cartao ausente, e
             * que nao custa nada porque anexar_linha ja faz fsync por linha. */

            /* ANTES do unmount, nao depois: e ele que liberta o FIL debaixo de
             * um FILE* que o arquivo diario mantem aberto entre linhas. */
            for (size_t i = 0; i < n_ganchos; i++) ganchos[i]();
            esp_vfs_fat_sdcard_unmount(SD_PONTO_MONTAGEM, cartao);
            cartao = NULL;
            montado = 0;
        }
    } else {
        /* Silenciar a tentativa falhada: sem cartao isto corre de 5 em 5
         * segundos para sempre, e encheria a consola de ruido que nao e novidade
         * nenhuma. O aviso ja esta no ecra.
         *
         * Calar so o TAG deste ficheiro nao chegava: quem grita mais alto e o
         * "vfs_fat_sdmmc" do IDF, com um ESP_LOGE por degrau da escada de
         * frequencias. O que ha por baixo desse (sdmmc_init, sdspi_host) so fala
         * em DEBUG, portanto nao precisa de mordaca. */
        static const char *const CALADOS[] = {"sd", "vfs_fat_sdmmc"};
        esp_log_level_t niveis[sizeof CALADOS / sizeof CALADOS[0]];
        for (size_t i = 0; i < sizeof CALADOS / sizeof CALADOS[0]; i++) {
            niveis[i] = esp_log_level_get(CALADOS[i]);
            esp_log_level_set(CALADOS[i], ESP_LOG_NONE);
        }
        (void)armazenamento_montar_sd();
        for (size_t i = 0; i < sizeof CALADOS / sizeof CALADOS[0]; i++) {
            esp_log_level_set(CALADOS[i], niveis[i]);
        }
        if (montado) ESP_LOGI(TAG, "cartao inserido");
    }

    return montado != antes;
}
