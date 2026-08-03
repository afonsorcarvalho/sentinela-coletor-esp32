/*
 * Costura entre o barramento, o ecra e a PROVA.
 *
 * Le o dispositivo, passa cada canal pelo detector de alarme, empurra para a UI
 * e para o MQTT, e — o que faz este coletor existir — grava cada linha assinada
 * no arquivo diario do cartao. Ate esta task, `arquivo_*`, `assinador_*` e
 * `formato_encadear` estavam todos no binario e nenhum era chamado: o
 * --gc-sections deitava-os fora e o que havia era telemetria.
 *
 * QUEM MANDA NO QUE:
 *   - canais, ids, limiares, fuso e ritmo  -> config_agente (cadastro do Odoo)
 *   - direccao da violacao                 -> detector (o unico que ve a serie)
 *   - bytes da linha e da cadeia           -> contrato/formato
 *   - se ha ficheiro para escrever         -> este ficheiro
 *
 * REGRAS QUE ESTE FICHEIRO TEM DE CUMPRIR, e que nao sao obvias a ler o codigo:
 *
 *  1. O INSTANTANEO DA CONFIG NAO SE ALIASA. A tarefa do esp-mqtt substitui a
 *     vigente por uma copia de 4 968 bytes sem atomicidade nenhuma; ler por
 *     ponteiro daria, uma vez por muitas, meia tabela de canais velha e meia
 *     nova — leituras atribuidas ao sensor errado. Por isso nao existe
 *     config_vigente(): so config_copiar_vigente().
 *
 *  2. O INSTANTANEO CONGELA ENQUANTO HOUVER FICHEIRO ABERTO. O cabecalho
 *     canonico e hasheado UMA VEZ na criacao e a cadeia corre dele; mudar um id
 *     ou o fuso a meio deixa o resto do dia debaixo de um cabecalho que ja nao o
 *     descreve, e mudar um sensor_id emite linhas para um sensor que o cadastro
 *     do cabecalho nao contem. Config nova adopta-se na VIRAGEM DO DIA.
 *
 *  3. A VIRAGEM SELA PRIMEIRO. O arquivo_abrir fecha o descritor anterior sem
 *     selar, portanto um abrir(dia_novo) a meia-noite abandonava o `.parcial` de
 *     ontem para sempre.
 *
 *  4. SEM IDENTIDADE NAO SE SELA NEM SE ALARMA. O fallback RDC 15 nao tem `map`
 *     — os seus canais comparam contagens cruas do ADC com 18-22 C, portanto um
 *     coletor nesse estado alarmaria sem parar e sem significado. E um ficheiro
 *     selado em nome de ninguem e pior do que ficheiro nenhum.
 *
 *  5. TUDO O QUE ESCREVE VIVE NESTA TAREFA. Ja nao e pelo barramento: o sd.c
 *     passou a serializar o SPI e o expansor do CS, e e por isso que um LEITOR
 *     noutra tarefa (o servidor de ficheiros) e seguro. E pela cadeia de hash e
 *     pelos descritores do arquivo, que nao tem trava nenhuma. Nao criar uma
 *     segunda tarefa de ESCRITA.
 */
#include <stdio.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_task_wdt.h"
#include "esp_timer.h"

#include "alarme/detector.h"
#include "app/coleta.h"
#include "armazenamento/arquivo.h"
#include "armazenamento/eventos.h"
#include "armazenamento/sd.h"
#include "aviso/padrao.h"
#include "contrato/formato.h"
#include "rede/config_agente.h"
#include "rede/mqtt_cliente.h"
#include "rede/relogio.h"
#include "rede/wifi.h"
#include "medicao/leitor.h"
#include "ui/ui.h"

static const char *TAG = "coleta";

#define UART_MODBUS   1     /* UART0 tem os pinos tomados pelo 485 (HARDWARE.md §7) */
#define PINO_TX      44
#define PINO_RX      43
#define BAUD       9600
#define ENDERECO      1

/*
 * Ritmo do LACO, que nao e o ritmo da LEITURA.
 *
 * A barra de estado, o diagnostico e o aviso de cartao vivem neste passo; a
 * leitura, o alarme e a linha assinada vivem no `intervalo_leitura_s` do
 * cadastro. Amarrar os dois — que era a tentacao obvia — congelava o relogio do
 * ecra durante o intervalo inteiro, e o default do cadastro sao 60 segundos.
 */
#define PERIODO_MS 1000

/* 5 s: quem acaba de meter o cartao fica a olhar para o ecra, e 30 s le-se como
 * avariado. Menos do que isto paga latencia de I2C sem necessidade — o CS do
 * cartao vive no expansor.
 *
 * TEMPO e nao ciclos, e isto foi medido: este ciclo NAO corre a 1 Hz. Com o
 * RS-485 sem dispositivo cada leitura espera o timeout, e uma volta chega a
 * levar varios segundos — contar "5 ciclos" dava perto de 30 s, exactamente o
 * valor que o spec diz que se le como avariado. Contar ciclos so funciona se o
 * ciclo tiver duracao fixa, e este nao tem. */
#define SD_VERIFICA_US (5 * 1000 * 1000)

/*
 * Batimento de 30 s, pela MESMA razao e pelo MESMO relogio que a sonda do
 * cartao. Era `ciclos % 30`, documentado como "de 30 em 30 s", e nao era: com o
 * RS-485 mudo o ciclo levava varios segundos e o batimento saia a cada ~3
 * minutos. E ele que diz a SPA que o coletor existe — sem ele so o LWT falaria,
 * e um coletor calado seria indistinguivel de um que nunca existiu — portanto
 * um batimento seis vezes mais lento do que o anunciado e uma janela de
 * invisibilidade seis vezes maior. Com o `intervalo_leitura_s` do cadastro a
 * mandar no ritmo da leitura, contar ciclos passaria a ser um erro que varia com
 * o cliente.
 */
#define BATIMENTO_US (30 * 1000 * 1000)

/*
 * A heap no CARTAO, de 5 em 5 minutos — dez vezes mais devagar que o batimento,
 * e de proposito.
 *
 * A conta, com a linha que o registrar_heap_no_cartao escreve: 43 bytes de
 * texto mais o carimbo de hora do eventos.c (28) e o '\n' dao ~72 bytes, ~80
 * quando a heap ainda esta saudavel e os numeros levam seis digitos. A 5 min
 * sao 12 linhas/h, 288 linhas/dia, ~21-23 KB/dia; o teto de 256 KB roda em
 * 11-12 dias, e com a geracao .1 guardam-se uns 22. Nenhum soak que fazemos
 * chega la, portanto a rotacao nunca come a prova do proprio ensaio, e ainda
 * sobra folga para as anomalias que dividem este arquivo.
 *
 * Nas 38 h do incidente isto da 456 amostras — de sobra para desenhar a curva
 * e dizer se foi vazamento (descida continua) ou pico (degrau e patamar).
 *
 * A cada batimento (30 s) nao: sao 2880 linhas/dia, ~207 KB/dia, o teto rodado
 * em pouco mais de um dia — um ensaio de 38 h ja perdia o proprio comeco — e
 * 5760 fopen/dia num cartao cujo CS mora atras do expansor I2C. O eventos.h diz
 * por escrito que este log e para anomalias e nao para o ritmo da coleta; 5 min
 * e o intervalo mais lento que ainda responde a pergunta.
 */
#define HEAP_LOG_US (300 * 1000 * 1000)

#define HISTERESE_N_MIN 1

/* Vai para o cabecalho canonico assinado. Nao ha outra fonte de versao no
 * projecto; quando houver (build_flags, git describe), e daqui que sai. */
#define FIRMWARE_VERSAO "0.1.0"

/* Andaime de bring-up: custa ~43 s de arranque, por isso fica desligado. Mantido
 * no codigo porque foi o que separou "modulo mudo" de "modulo noutro endereco",
 * e a proxima instalacao vai precisar da mesma resposta. */
#define VARRER_ENDERECOS_NO_ARRANQUE 0

/*
 * ANDAIME DE BANCADA — sela o dia a forca N segundos depois de o abrir, para se
 * poder ver a selagem e passar o `.txt` pelo validador sem esperar pela
 * meia-noite.
 *
 * COMO E QUE SE GARANTE QUE NAO FICA LIGADO EM PRODUCAO: e uma macro que so
 * existe se for definida na linha de comando da build (`PLATFORMIO_BUILD_FLAGS=
 * -DCOLETA_SELAGEM_FORCADA_S=90 pio run -e coletor`). Nao esta no
 * platformio.ini, nao esta em sdkconfig nenhum, nao esta em CMakeLists nenhum —
 * um `pio run -e coletor` limpo NAO a tem, e `grep -rn COLETA_SELAGEM_FORCADA_S`
 * mostra este bloco e mais nada. Nao ha caminho de execucao que a ligue: nem
 * NVS, nem MQTT, nem ecra, portanto nenhum estado gravado a pode ressuscitar
 * numa placa que ja foi para o campo. E quando esta ligada GRITA — um ESP_LOGE
 * por ciclo, com o nome da macro.
 */
#ifdef COLETA_SELAGEM_FORCADA_S
#warning "COLETA_SELAGEM_FORCADA_S ligado: firmware de bancada, nao de campo"

#include "crypto/assinador.h"

/*
 * Despeja um ficheiro selado na serial entre marcas, para o reconstruir na Pi e
 * o passar pelo ingestao/validador.py real — a mesma receita da
 * test_target_arquivo, mas sobre um ficheiro que saiu do LACO DE PRODUCAO e nao
 * de uma suite. Vive dentro do mesmo #ifdef que a selagem forcada de proposito:
 * ler ficheiros do cartao pela serial e uma porta que nao tem nada que existir
 * num firmware de campo.
 */
static void despejar_selado(const char *caminho, const char *marca) {
    FILE *f = fopen(caminho, "rb");
    if (!f) {
        ESP_LOGE(TAG, "despejo: %s nao abriu", caminho);
        return;
    }
    char buf[256];
    printf("\n===%s-INICIO===\n", marca);
    while (fgets(buf, sizeof buf, f)) fputs(buf, stdout);
    fclose(f);
    printf("===%s-FIM===\n", marca);
}
#endif

/* ---------------------------------------------------------------------------
 * Estado
 * ------------------------------------------------------------------------ */

/*
 * O instantaneo. Estatico e nao na pilha: sao ~5 kB e a tarefa tem 8 kB no
 * total, dos quais o assinador ja pede ~3,2 kB de pico.
 */
static config_t s_cfg;
static int s_cfg_carregada;

/*
 * O DIA a que o instantaneo esta preso — e nao um simples "ha ficheiro aberto".
 *
 * O congelamento esteve preso ao `s_arquivando`, e isso estava errado: o
 * `largar_arquivos()` poe-no a zero em tres sitios que NAO sao a viragem do dia
 * (cartao desmontado, e as duas falhas de gravacao). Bastava um fsync a falhar
 * num sector mau para o portao se abrir a meio do dia. Uma config nova com
 * outro `hub_id` criava entao um SEGUNDO ficheiro para o mesmo dia, com
 * cabecalho novo e a cadeia a recomecar em seq=1, e o primeiro — cheio de
 * linhas assinadas — ficava com um nome que a varredura de orfaos, que monta os
 * nomes a partir dos ids CORRENTES, nunca mais consegue formar. Perdido para
 * sempre. Vazio quer dizer "nunca se abriu dia nenhum", e ai a config entra sem
 * esperar por uma viragem que pode nao chegar.
 */
static char s_cfg_dia[11];

static estado_sensor_t s_estado[CONFIG_MAX_CANAIS];
static int64_t s_alarme_desde[CONFIG_MAX_CANAIS];

/* 0 leituras, 1 alarmes — a mesma ordem do campo `tipo` do arquivo_t, e o
 * indice e usado como tipo. Dois descritores abertos entre linhas de proposito:
 * reabrir por linha custaria reler e re-verificar o dia inteiro. */
static arquivo_t s_arq[2];
static int s_arquivando;

static char s_ultimo_selado[11];
static int s_varreu_orfaos;

/* ---------------------------------------------------------------------------
 * Arquivo diario
 * ------------------------------------------------------------------------ */

/* Os campos do arquivo_t que vem do instantaneo. O `tipo` e a `data_atual` sao
 * de quem chama. */
static void preparar(arquivo_t *a, int tipo) {
    memset(a, 0, sizeof *a);
    snprintf(a->coletor_id, sizeof a->coletor_id, "%s", s_cfg.coletor_id);
    snprintf(a->hub_id, sizeof a->hub_id, "%s", s_cfg.hub_id);
    snprintf(a->cliente_id, sizeof a->cliente_id, "%s", s_cfg.cliente_id);
    snprintf(a->site_id, sizeof a->site_id, "%s", s_cfg.site_id);
    snprintf(a->firmware, sizeof a->firmware, "%s", FIRMWARE_VERSAO);
    snprintf(a->tz_offset, sizeof a->tz_offset, "%s", s_cfg.tz_offset);
    a->tipo = tipo;
}

/*
 * Fecha os dois sem selar. E tambem o gancho que o sd.c chama antes de
 * desmontar: o esp_vfs_fat_sdcard_unmount liberta o FIL por baixo de um FILE*
 * que continua com ar de valido.
 */
static void largar_arquivos(void) {
    if (s_arq[0].f || s_arq[1].f) ESP_LOGW(TAG, "arquivo do dia fechado sem selar");
    arquivo_fechar(&s_arq[0]);
    arquivo_fechar(&s_arq[1]);
    s_arquivando = 0;
    /* Voltar a varrer. O cartao pode ter saido A MEIO da varredura, e nesse
     * caso a contagem parcial que ela devolveu (>= 0) ficava carimbada como
     * "ja varri" para o resto do arranque; e o cartao que volta pode ser outro,
     * com dias por selar que este coletor nunca viu. Custa um opendir por
     * reinsercao. */
    s_varreu_orfaos = 0;
}

static void selar_dia(void) {
    for (int t = 0; t < 2; t++) {
        /* O arquivo_selar limpa a data_atual em sucesso; guardar antes. */
        char dia[11];
        snprintf(dia, sizeof dia, "%s", s_arq[t].data_atual);
        if (!dia[0]) continue;
        if (arquivo_selar(&s_arq[t]) == 0) {
            snprintf(s_ultimo_selado, sizeof s_ultimo_selado, "%s", dia);
        } else {
            ESP_LOGE(TAG, "%s de %s ficou por selar", t ? "alarmes" : "leituras", dia);
            /* O dia seguinte abre na mesma, e o `preparar()` apaga a
             * `data_atual` — a partir daqui ninguem se lembra da data de ontem.
             * Reagendar a varredura e o que a volta a encontrar, pelo nome no
             * cartao, sem esperar por um reinicio que pode nunca vir. */
            s_varreu_orfaos = 0;
        }
    }
    s_arquivando = 0;
    /* O dia acabou: o instantaneo deixa de estar preso a ele e a config nova
     * entra na proxima abertura. E a UNICA porta por onde entra. */
    s_cfg_dia[0] = '\0';
}

/* `origem` diz POR QUE este dia esta a ser aberto agora, e vai para o cabecalho
 * assinado das duas partes. Os dois tipos levam a MESMA origem: leituras e
 * alarmes sao o mesmo dia e nascem da mesma anomalia — deixa-los divergir
 * poria o Hub a auditar metade do dia. Na parte 1 o campo nem chega a ser
 * emitido (formato.h). */
static int abrir_dia(const char *data, const char *origem) {
    for (int t = 0; t < 2; t++) {
        preparar(&s_arq[t], t);
        int r = arquivo_abrir(&s_arq[t], data, origem);
        if (r != 0) {
            /* Um dos dois abriu e o outro nao: nao se grava metade do dia. */
            largar_arquivos();
            return r;
        }
    }
    s_arquivando = 1;
    snprintf(s_cfg_dia, sizeof s_cfg_dia, "%s", data);   /* o instantaneo prende-se ao dia */
    /* O `seq` DIZ SE RETOMOU. Um arranque a meio do dia tem de continuar a
     * cadeia, nao recomecar, e as duas coisas sao indistinguiveis num log que
     * so diga "aberto": e o numero da proxima linha que separa uma da outra. */
    ESP_LOGI(TAG, "arquivo de %s aberto (config v%u, %u canais, %s): "
                  "leituras retoma em seq=%u, alarmes em seq=%u",
             data, s_cfg.config_version, (unsigned)s_cfg.n_canais, s_cfg.coletor_id,
             s_arq[0].seq, s_arq[1].seq);
    return 0;
}

/* Re-regista a tabela de canais na UI e zera o estado de alarme. So corre
 * quando o instantaneo muda, ou seja nunca a meio de um dia. */
static void adoptar_canais(void) {
    /*
     * Apagar o vidro ANTES de registar a tabela nova. Descer de 16 canais para 2
     * deixava 14 tiles congelados no ultimo valor que tiveram, para sempre — e
     * um sensor que desapareceu ESTANDO EM ALARME ficava com a faixa vermelha
     * acesa, porque o `ui_alarme_esconder` do laco so passa pelos canais que
     * ainda estao na tabela. Esconder primeiro, com os ids ANTIGOS, que e o que
     * o s_estado ainda tem nesta linha.
     */
    for (size_t i = 0; i < CONFIG_MAX_CANAIS; i++) {
        if (s_estado[i].sensor_id[0]) ui_alarme_esconder(s_estado[i].sensor_id);
    }
    ui_limpar_sensores();

    memset(s_estado, 0, sizeof s_estado);
    memset(s_alarme_desde, 0, sizeof s_alarme_desde);
    for (size_t i = 0; i < s_cfg.n_canais; i++) {
        const canal_cfg_t *c = &s_cfg.canais[i];
        snprintf(s_estado[i].sensor_id, sizeof s_estado[i].sensor_id, "%s", c->sensor_id);
        /* ui_registrar_sensor e idempotente por sensor_id — sem isso cada
         * versao de config acrescentava um tile fantasma para a mesma entrada. */
        ui_registrar_sensor(c->sensor_id, c->area_id, c->unidade,
                            c->tem_min, c->limite_min, c->tem_max, c->limite_max);
    }
}

/*
 * A maquina de estados do arquivo, uma vez por volta do laco. Tres decisoes:
 * fechar o que ja nao serve, adoptar config nova, abrir o dia.
 */
static void manter_arquivo(const char *data, int tem_data) {
    if (s_arquivando) {
        if (!armazenamento_montado()) {
            /* Sem cartao nao se sela: o rodape e o rename precisam do ficheiro.
             * O dia retoma-se — cadeia e tudo — quando o cartao voltar. */
            largar_arquivos();
        } else if (!tem_data || strcmp(data, s_arq[0].data_atual) != 0) {
            selar_dia();   /* viragem do dia: SELAR primeiro (regra 3) */
        }
    }
    if (s_arquivando) return;

    /*
     * A adopcao de config nova (regra 2), e o portao olha para o DIA e nao para
     * "ha ficheiro aberto" — ver o comentario do s_cfg_dia. Enquanto o dia for o
     * mesmo a que o instantaneo se prendeu, uma config nova espera pela
     * meia-noite, mesmo que o ficheiro tenha fechado por falha de gravacao ou
     * por o cartao ter saido.
     *
     * A `config_version` e monotona (o config_aplicar so aceita estritamente
     * maior), portanto serve de identidade do conteudo; o flag cobre a primeira
     * volta, em que a vigente pode ser o fallback e ter versao 0 tal como o
     * s_cfg ainda por preencher.
     *
     * Sem hora nao se compara data nenhuma: `tem_data` a falso com um dia ja
     * preso mantem o instantaneo, porque nao ha como saber se o dia virou.
     */
    int outro_dia = !s_cfg_dia[0] || (tem_data && strcmp(data, s_cfg_dia) != 0);
    if (!s_cfg_carregada ||
        (s_cfg.config_version != config_versao_aplicada() && outro_dia)) {
        config_copiar_vigente(&s_cfg);
        s_cfg_carregada = 1;
        adoptar_canais();
        if (!config_identidade_completa(&s_cfg)) {
            ESP_LOGW(TAG, "sem identidade do cadastro: vigia mas nao alarma nem sela");
        }
    }

    if (!tem_data) return;                          /* relogio por sincronizar */
    if (!armazenamento_montado()) return;
    if (!config_identidade_completa(&s_cfg)) return;   /* regra 4 */

    if (!s_varreu_orfaos) {
        /* Uma vez por arranque, e so agora: precisa dos tres ao mesmo tempo —
         * cartao, hora e identidade. Um dia que ficou por selar numa queda de
         * energia nao tem mais ninguem que lhe toque. */
        arquivo_t modelo;
        preparar(&modelo, 0);
        int n = arquivo_selar_orfaos(&modelo, data);
        if (n >= 0) {
            s_varreu_orfaos = 1;
            if (n) ESP_LOGW(TAG, "%d arquivo(s) orfao(s) selados no arranque", n);
        }
    }

    /*
     * O DIA JA SELADO ABRE UMA PARTE NOVA. Aqui morava o `s_dia_recusado`, e
     * foi ele o incidente de 2026-08-01: a placa selou o dia as 03:28, reiniciou
     * 34 s depois com o mesmo dia no relogio, carimbou a recusa e passou a sair
     * desta funcao ANTES de olhar para o cartao — 20 h 40 min e ~15 000 leituras
     * que existiram e nao estao em lugar nenhum. Apagar o arquivo do cartao nao
     * adiantava: a recusa vivia na RAM ate a meia-noite.
     *
     * A pergunta tem de ser feita ANTES de abrir, porque a `origem` entra no
     * cabecalho assinado e depois do arquivo_abrir e tarde.
     */
    /* Um modelo preparado do instantaneo, e NAO o `s_arq[0]` como estava: num
     * arranque a frio o s_arq[0] ainda esta a zeros, o nome que o
     * arquivo_dia_tem_selado montaria com ids vazios e ilegal, e a resposta
     * saia "nao ha nada selado" — em cima do reinicio, que e exatamente o
     * caso do incidente. Mesmo padrao da varredura de orfaos logo acima. */
    /*
     * PERGUNTA-SE PELAS LEITURAS (tipo 0) e a resposta governa os DOIS. E uma
     * escolha, nao um descuido: os dois tipos selam juntos no selar_dia,
     * portanto so divergem se a selagem de um falhar e a do outro nao, e ai um
     * reinicio no mesmo dia da uma parte 2 de alarmes com `origem: normal` num
     * cabecalho v4 — rotulo errado, sem uma linha perdida (o arquivo_abrir
     * escolhe a parte certa por tipo de qualquer forma, e a cadeia continua a
     * fechar). Perguntar pelos dois custava um stat a mais por abertura e
     * obrigava o abrir_dia a carregar duas origens, para acertar um rotulo num
     * caso de dupla falha. Se algum dia o Hub passar a decidir auditoria por
     * este campo, e aqui que se muda.
     */
    arquivo_t modelo;
    preparar(&modelo, 0);
    int ja_selado = arquivo_dia_tem_selado(&modelo, data);
    const char *origem = ja_selado ? FORMATO_ORIGEM_POS_SELAGEM : FORMATO_ORIGEM_NORMAL;

    int r = abrir_dia(data, origem);
    if (r != 0) {
        ESP_LOGE(TAG, "arquivo de %s nao abriu (%d)", data, r);
        return;
    }
    if (ja_selado) {
        /* No cartao e nao so no serial: o incidente durou 20 h e o unico sinal
         * de que alguma coisa se tinha passado foi um ESP_LOGW que ninguem
         * estava a ver. So na transicao — nunca por leitura (eventos.h). */
        eventos_registrar("dia %s ja selado; abriu parte %u (seq %u)",
                          data, s_arq[0].parte, s_arq[0].seq);
    }
}

/*
 * Uma falha de gravacao larga o dia de proposito, em vez de insistir: o fprintf
 * pode ter deixado meia linha no cartao, e a reabertura passa pelo
 * arquivo_reparar_cauda, que e quem a corta. Insistir por cima dela punha as
 * linhas seguintes depois de lixo, e o validador recusa o dia INTEIRO a partir
 * da primeira que nao encadeia.
 *
 * O QUE MUDOU NA T15: largar deixou de querer dizer ESPERAR. Antes o dia ficava
 * fechado ate a volta seguinte de `manter_arquivo`, e as leituras desse
 * intervalo nao iam a lado nenhum. Agora sela-se o que ficou para tras e abre-se
 * uma parte nova na hora, com `origem: falha_de_gravacao` no cabecalho assinado
 * para o Hub saber que aquele corte teve causa.
 *
 * A SELAGEM E OBRIGATORIA e nao arrumacao: a parte nova le o `hash_final` do
 * rodape da anterior para semear a cadeia. Sem rodape, o arquivo_abrir recusa-se
 * a abrir (nao inventa elo) e o dia parava na mesma.
 *
 * UMA RECUPERACAO POR VOLTA, e nao por linha. O `gravar_leitura` corre por
 * CANAL, e o `gravar_alarme` corre a seguir na mesma iteracao sem reavaliar o
 * `s_arquivando` — sem esta trava, um cartao que recusa toda escrita paga uma
 * selagem + uma parte nova POR LINHA. Com 16 canais o teto de
 * ARQUIVO_PARTES_MAX queimava em ~7 voltas, e a seguir o arquivo_abrir devolve
 * -1 e o coletor fica mudo ate a meia-noite: exatamente o incidente que estas
 * partes existem para fechar. Tambem e o que mantem o eventos_registrar nas
 * TRANSICOES e nao por leitura (eventos.h) — na tempestade seriam dois fopen
 * por linha falhada num cartao cujo CS mora atras do expansor I2C.
 *
 * A segunda entrada LARGA e sai. Largar (e nao seguir) e o que impede o
 * `selar_dia` de correr com o dia ja largado: ele limparia o `s_cfg_dia` e a
 * reposicao la em baixo escreveria "" por cima, abrindo o portao da config a
 * meio do dia — o defeito critico que o comentario do s_cfg_dia descreve.
 *
 * ponytail: o tecto e um cartao cheio, em que cada VOLTA paga uma reabertura
 * (reler o dia todo) e uma parte nova para falhar outra vez. Se isso vier a
 * incomodar, o que falta e um recuo exponencial aqui — nao mais estado no
 * arquivo.c.
 */
static int s_recuperou_nesta_volta;

static void falha_de_gravacao(void) {
    if (s_recuperou_nesta_volta) {
        largar_arquivos();
        return;
    }
    s_recuperou_nesta_volta = 1;

    ESP_LOGE(TAG, "gravacao falhou; largando o dia e abrindo parte nova");
    eventos_registrar("falha de gravacao em %s; abrindo parte nova",
                      s_arq[0].data_atual);

    /* O `selar_dia` limpa a `data_atual` em sucesso; guardar antes. */
    char dia[11];
    snprintf(dia, sizeof dia, "%s", s_arq[0].data_atual);

    /*
     * Fechar antes de selar NAO impede o selar — a pergunta obvia, e a resposta
     * esta no arquivo_selar: ele monta o caminho a partir da `data_atual` e da
     * `parte`, REABRE o `.parcial` por caminho e ele proprio chama
     * arquivo_fechar primeiro. O que ele precisa e da `data_atual`, e o
     * arquivo_fechar so mexe no descritor.
     *
     * Sao redundantes no caminho feliz (mutante equivalente, verificado) e
     * ficam por um caso so: o arquivo_selar devolve -1 no guard do
     * montar_caminhos ANTES de chegar ao seu proprio arquivo_fechar, e o
     * abrir_dia logo a seguir passa pelo preparar(), que faz memset do struct
     * — o FILE* ficava perdido sem ninguem para o fechar.
     *
     * Ate a revisao desta task havia uma SEGUNDA entrada aqui na mesma volta
     * (o gravar_alarme a seguir ao gravar_leitura), em que o selar_dia saltava
     * os dois tipos e estas duas linhas eram a unica coisa a fechar os
     * descritores. A trava por volta la em cima fechou esse caminho, e elas
     * voltaram a ser puramente defensivas.
     */
    arquivo_fechar(&s_arq[0]);
    arquivo_fechar(&s_arq[1]);
    selar_dia();

    /*
     * O `selar_dia` limpa o `s_cfg_dia` porque para ele o dia ACABOU — e aqui
     * nao acabou. Sem repor, um `abrir_dia` que tambem falhe deixava o portao da
     * config aberto a meio do dia, e e esse exatamente o defeito critico que o
     * comentario do s_cfg_dia descreve: config nova com outro `hub_id` cria um
     * SEGUNDO arquivo para o mesmo dia e o primeiro fica com um nome que a
     * varredura de orfaos nunca mais consegue formar. No caminho feliz o
     * abrir_dia repoe o mesmo valor logo a seguir; esta linha e para o outro.
     */
    snprintf(s_cfg_dia, sizeof s_cfg_dia, "%s", dia);

    /* Se o selar_dia acima falhou, o `.parcial` continua aberto e este
     * abrir_dia RETOMA-O em vez de criar parte nova — e a retomada nao reescreve
     * cabecalho, portanto esta origem e descartada em silencio e o corte fica
     * sem causa declarada no header. E o mal menor: o outro caminho seria
     * recusar-se a gravar, que e o defeito que esta task fecha. O evento no
     * cartao, esse, fica na mesma. */
    (void)abrir_dia(dia, FORMATO_ORIGEM_FALHA_GRAV);
}

static void gravar_leitura(const canal_cfg_t *c, const char *ts, const leitura_t *l) {
    /* FORMATO_LINHA_MAX e nao 512: 512 devolve -1 numa entrada longa mas
     * perfeitamente legal, e devolve-o sem sintoma local nenhum. */
    char linha[FORMATO_LINHA_MAX], h[FORMATO_HASH_HEX];
    if (formato_linha_leitura(linha, sizeof linha, s_arq[0].hash, s_arq[0].seq, ts,
                              c->sensor_id, c->area_id, c->tipo_medida, l->valor,
                              c->unidade, c->protocolo_origem, l->status,
                              c->cert_ver, c->cal_ganho, c->cal_offset, h) < 0) {
        ESP_LOGE(TAG, "linha de leitura de %s recusada pelo formato", c->sensor_id);
        return;
    }
    if (arquivo_registrar_linha(&s_arq[0], linha, h) != 0) falha_de_gravacao();
}

static void gravar_alarme(const canal_cfg_t *c, const char *ts,
                          const evento_alarme_t *ev, double valor) {
    char linha[FORMATO_LINHA_MAX], h[FORMATO_HASH_HEX];
    /* Os nomes vem do contrato e a DIRECCAO vem do detector, nunca dos limites:
     * e ele que viu a sequencia. Deduzi-la aqui era a divergencia entre o tile e
     * o cartao de alarme que a UI ja teve, e num ficheiro assinado seria pior. */
    if (formato_linha_alarme(linha, sizeof linha, s_arq[1].hash, s_arq[1].seq, ts,
                             c->sensor_id, c->area_id, c->tipo_medida,
                             ev->tipo_evento == 1 ? "entrada_alarme" : "saida_alarme",
                             ev->tipo_violacao == 1 ? "acima_limite" : "abaixo_limite",
                             valor, c->tem_min, c->limite_min,
                             c->tem_max, c->limite_max, h) < 0) {
        ESP_LOGE(TAG, "linha de alarme de %s recusada pelo formato", c->sensor_id);
        return;
    }
    if (arquivo_registrar_linha(&s_arq[1], linha, h) != 0) falha_de_gravacao();
}

/* ---------------------------------------------------------------------------
 * Ciclo de leitura
 * ------------------------------------------------------------------------ */

static void ciclo_de_leitura(void) {
    size_t n = s_cfg.n_canais;
    if (n == 0) return;

    /* A trava do falha_de_gravacao e POR VOLTA: e aqui que ela se arma. */
    s_recuperou_nesta_volta = 0;

    leitura_t leituras[CONFIG_MAX_CANAIS];
    leitor_ler_dispositivo(ENDERECO, s_cfg.canais, n, leituras);

    /*
     * Publicar e gravar so com hora fidedigna. Um timestamp inventado circula
     * pela API e pela SPA como se fosse medicao, e depois nao ha como
     * distingui-lo de um bom — pior do que o silencio. Num ficheiro assinado
     * seria prova de uma coisa que nao aconteceu.
     */
    char ts[40];
    int tem_hora = relogio_iso8601(ts, sizeof ts) == 0;

    /*
     * Sem identidade do cadastro os canais sao os do fallback RDC 15, que NAO
     * tem `map`: o numero que sai e a contagem crua do ADC comparada com
     * 18-22 C. Nao e leitura. Portanto nao alarma, nao publica, nao grava, e o
     * vidro diz "por configurar" em vez de um valor com ar de certo.
     */
    int configurado = config_identidade_completa(&s_cfg);
    unsigned hist = s_cfg.alarme_n < HISTERESE_N_MIN ? HISTERESE_N_MIN : s_cfg.alarme_n;

    for (size_t i = 0; i < n; i++) {
        canal_cfg_t *c = &s_cfg.canais[i];
        const char *status = configurado ? leituras[i].status : "por_configurar";
        int ok = configurado && strcmp(leituras[i].status, "ok") == 0;

        evento_alarme_t ev = {0, 0, 0};
        if (configurado) {
            ev = detector_avaliar(&s_estado[i], ok, leituras[i].valor,
                                  c->tem_min, c->limite_min, c->tem_max, c->limite_max,
                                  hist, s_cfg.alarme_margem);
            if (ev.houve_evento && ev.tipo_evento == 1) {
                s_alarme_desde[i] = esp_timer_get_time();
            }
        }

        if (configurado && tem_hora) {
            /*
             * O CARTAO PRIMEIRO. MQTT e conveniencia, nao prova (mqtt_cliente.h)
             * — e nenhuma das duas publicacoes pode atrasar ou impedir a linha
             * assinada. Publicacao falhada nunca propaga erro para aqui.
             */
            if (s_arquivando) {
                /* Toda a leitura vai para o ficheiro, com o `status_leitura` que
                 * ela tem. O DESIGN §"Dispositivo Modbus nao responde" e
                 * explicito: "grava linha com status_leitura = sensor_offline
                 * (linha existe, com prova)". Um dia inteiro sem linhas nenhumas
                 * e indistinguivel de um coletor que nao correu; a coluna
                 * `status_leitura` existe precisamente para a diferenca. */
                gravar_leitura(c, ts, &leituras[i]);
                if (ev.houve_evento) gravar_alarme(c, ts, &ev, leituras[i].valor);
            }

            mqtt_publicar_telemetria(c->sensor_id, ts, c->tipo_medida,
                                     leituras[i].valor, c->unidade, c->area_id,
                                     leituras[i].status);
            if (ev.houve_evento) {
                mqtt_publicar_alarme(c->sensor_id, ts, c->area_id, c->tipo_medida,
                                     ev.tipo_evento == 1 ? "entrada_alarme" : "saida_alarme",
                                     ev.tipo_violacao == 1 ? "acima_limite" : "abaixo_limite",
                                     leituras[i].valor,
                                     c->tem_min, c->limite_min, c->tem_max, c->limite_max);
            }
        }

        ui_atualizar_leitura(c->sensor_id, leituras[i].valor, c->unidade, status,
                             s_estado[i].em_alarme,
                             c->tem_min, c->limite_min, c->tem_max, c->limite_max);

        if (s_estado[i].em_alarme) {
            unsigned long seg =
                (unsigned long)((esp_timer_get_time() - s_alarme_desde[i]) / 1000000);
            ui_alarme_mostrar(c->sensor_id, leituras[i].valor,
                              s_estado[i].tipo_violacao == 1 ? "acima" : "abaixo", seg);
            aviso_sensor(c->sensor_id, 1);
        } else {
            ui_alarme_esconder(c->sensor_id);
            aviso_sensor(c->sensor_id, 0);
        }
    }
}

/*
 * A heap no eventos.log, de HEAP_LOG_US em HEAP_LOG_US.
 *
 * Existe porque a unica medida de heap que havia era o ESP_LOGI do batimento, e
 * o USB Serial/JTAG desta placa emudece na segunda abertura da porta
 * (armadilha 13): observar 38 h de degradacao exigia um cabo ligado e uma unica
 * sessao de terminal viva o dia e meio inteiro. Nao e viavel, e foi por isso que
 * o travamento de 2026-08-02 ficou sem diagnostico.
 *
 * E a saida que sobrevive a morte da REDE, que foi a ordem exata do incidente:
 * o MQTT calou-se as 17:04 e o cartao continuou a aceitar linhas ate as 18:45.
 * O status retido leva so os minimos (ver mqtt_payload.h); aqui vao os QUATRO,
 * porque um log tecnico nao e contrato de ninguem e os dois numeros a mais
 * custam 20 bytes por linha em vez de uma chave que a SPA carrega para sempre.
 *
 * As mesmas palavras do ESP_LOGI do batimento, de proposito: quem tiver as duas
 * saidas em maos compara-as sem traduzir nada.
 *
 * O prazo entra por ponteiro em vez de ser um estatico aqui dentro para que o
 * teste de host consiga andar com o relogio sem depender da ordem dos testes.
 */
static void registrar_heap_no_cartao(int64_t agora, int64_t *proximo_us) {
    if (agora < *proximo_us) return;
    *proximo_us = agora + HEAP_LOG_US;
    eventos_registrar("heap int %u (min %u), DMA %u (min %u)",
                      (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                      (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
                      (unsigned)heap_caps_get_free_size(MALLOC_CAP_DMA),
                      (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_DMA));
}

/* ---------------------------------------------------------------------------
 * Tarefa
 * ------------------------------------------------------------------------ */

static void tarefa_coleta(void *arg) {
    (void)arg;

    if (leitor_iniciar(UART_MODBUS, PINO_TX, PINO_RX, -1, BAUD, 'N', 1) != 0) {
        ESP_LOGE(TAG, "UART do Modbus nao arrancou; a tarefa termina");
        vTaskDelete(NULL);
        return;
    }

#if VARRER_ENDERECOS_NO_ARRANQUE
    /* TEMPORARIO (bring-up). Perguntar so ao endereco configurado nao distingue
     * "modulo noutro endereco" de "modulo mudo". Uma passagem por 1..8 custa
     * ~12 s de arranque e responde a pergunta de uma vez. Apagar quando o
     * barramento estiver a dar leituras. */
    config_copiar_vigente(&s_cfg);
    leitura_t descartar[CONFIG_MAX_CANAIS];
    /* Duas passagens: a atribuicao de pinos da wiki e a contraria. A wiki diz
     * RXD=43/TXD=44, mas transmitimos bem e nao recebemos nada, e a unica
     * maneira de excluir uma troca na documentacao e experimentar. */
    const struct { int tx, rx; } PINOS[] = {{PINO_TX, PINO_RX}, {PINO_RX, PINO_TX}};
    for (int p = 0; p < 2; p++) {
        ESP_LOGW(TAG, "varredura: tx=%d rx=%d a %d baud", PINOS[p].tx, PINOS[p].rx, BAUD);
        if (leitor_iniciar(UART_MODBUS, PINOS[p].tx, PINOS[p].rx, -1, BAUD, 'N', 1) != 0) {
            ESP_LOGE(TAG, "  reconfiguracao falhou");
            continue;
        }
        for (uint8_t a = 1; a <= 8; a++) {
            int r = leitor_ler_dispositivo(a, s_cfg.canais, s_cfg.n_canais, descartar);
            ESP_LOGW(TAG, "  tx=%d rx=%d endereco %u: %s",
                     PINOS[p].tx, PINOS[p].rx, a, r == 0 ? "RESPONDE" : "sem resposta");
        }

        /* Sonda com FC03 no endereco 1. O manual do N4AIB16 diz que esta funcao
         * devolve excepcao 0x02 neste modulo — logo QUALQUER byte de volta aqui
         * prova que o caminho completo funciona, e o silencio ate com um pedido
         * que ele deveria recusar diz que ele nunca nos ouve. */
        uint8_t cru[16];
        int nb = leitor_sondar(1, 0x03, 0x0000, 0x0010, cru, sizeof cru, 1500);
        if (nb > 0) {
            ESP_LOGW(TAG, "  FC03 devolveu %d bytes: %02x %02x %02x %02x %02x",
                     nb, cru[0], nb > 1 ? cru[1] : 0, nb > 2 ? cru[2] : 0,
                     nb > 3 ? cru[3] : 0, nb > 4 ? cru[4] : 0);
        } else {
            ESP_LOGW(TAG, "  FC03 tambem mudo (%d)", nb);
        }
    }
    /* Voltar a atribuicao da wiki para o ciclo normal. */
    leitor_iniciar(UART_MODBUS, PINO_TX, PINO_RX, -1, BAUD, 'N', 1);
#endif

    /* Zero: a primeira volta sonda e le logo, em vez de esperar por uma resposta
     * que o main.c ja deu no arranque. */
    int64_t proxima_sonda_sd_us = 0, proximo_batimento_us = 0, proxima_leitura_us = 0;
    int64_t proximo_heap_log_us = 0;
#ifdef COLETA_SELAGEM_FORCADA_S
    int64_t selagem_forcada_us = 0;
#endif

    /*
     * WATCHDOG — INSCRICAO DESTA TAREFA.
     *
     * Porque ESTA: e a tarefa que produz a prova. Se ela para, o coletor deixa
     * de medir, de assinar e de gravar, e nao ha nada no aparelho que perceba —
     * foi exatamente o que aconteceu em 2026-08-02, quando a placa parou as
     * 18:45:29 e ficou 1690 s parada ate alguem olhar para a tela. A cadencia
     * dela e conhecida e apertada (PERIODO_MS = 1000), o que faz dela tambem o
     * melhor sensor de saude que ha: o cao e alimentado uma vez por segundo, e
     * um timeout de 60 s so dispara com 60 voltas perdidas.
     *
     * DEPOIS da varredura de enderecos: aquele bloco de bring-up gasta ~12 s a
     * falar com o barramento antes da primeira volta do laco, e inscrever-se
     * antes dele punha a placa a reiniciar no arranque com o firmware de
     * bancada. O cao so passa a vigiar quando ha um ritmo para vigiar.
     *
     * O NUMERO (60 s) e a conta que o justifica estao no sdkconfig.defaults,
     * junto do CONFIG_ESP_TASK_WDT_TIMEOUT_S. Em resumo: o maior bloqueio
     * LEGITIMO ja medido nesta tarefa e 21 s (docs/provas/2026-08-02-congelamento),
     * e 60 s deixa 39 s de folga.
     *
     * Sem ESP_ERROR_CHECK: um coletor que nao consegue inscrever-se no watchdog
     * ainda mede e ainda assina, e derrubar o laco da prova por causa da rede de
     * seguranca seria a rede de seguranca a causar a avaria que existe para
     * evitar. Fica alto no log e segue.
     */
    if (esp_task_wdt_add(NULL) != ESP_OK) {
        ESP_LOGE(TAG, "coleta NAO entrou no watchdog: um congelamento desta "
                      "tarefa volta a precisar de alguem a olhar para a tela");
    }

    while (1) {
        /*
         * No TOPO do laco e nao no fim: o `vTaskDelay` la em baixo e o unico
         * ponto em que esta tarefa dorme, e alimentar o cao logo a seguir a
         * acordar mede a volta INTEIRA. Alimentar no fim media a volta menos o
         * ultimo bloco, que e justamente onde vive a escrita no cartao.
         */
        esp_task_wdt_reset();

        int64_t agora = esp_timer_get_time();

        char data[11] = {0};
        int tem_data = relogio_data(data, sizeof data) == 0;

        manter_arquivo(data, tem_data);

#ifdef COLETA_SELAGEM_FORCADA_S
        ESP_LOGE(TAG, "COLETA_SELAGEM_FORCADA_S=%d LIGADO — firmware de bancada",
                 COLETA_SELAGEM_FORCADA_S);
        if (s_arquivando) {
            if (selagem_forcada_us == 0) {
                selagem_forcada_us = agora + (int64_t)COLETA_SELAGEM_FORCADA_S * 1000000;
            } else if (agora >= selagem_forcada_us) {
                char dia[11];
                snprintf(dia, sizeof dia, "%s", s_arq[0].data_atual);
                /* A PARTE CORRENTE, guardada antes do selar_dia. Com as partes
                 * encadeadas o dia deixou de ser um arquivo so, e um caminho
                 * montado sem sufixo despeja sempre a parte 1 — quem usasse
                 * este despejo para depurar uma anomalia estaria a olhar
                 * precisamente para o arquivo em que ela NAO esta. Os dois
                 * tipos guardam-se a parte porque nada obriga leituras e
                 * alarmes a estarem na mesma parte. */
                unsigned parte_l = s_arq[0].parte, parte_a = s_arq[1].parte;
                ESP_LOGE(TAG, "selagem FORCADA do dia %s (partes %u/%u)",
                         dia, parte_l, parte_a);
                selar_dia();

                /* Calar TODOS os logs durante o despejo. Uma linha de log de
                 * outra tarefa (o "vivo" do main, o wifi, o mqtt) no meio do
                 * ficheiro entrava na reconstrucao e a cadeia de hash acusava —
                 * o erro nao passaria despercebido, mas custava uma corrida. */
                esp_log_level_t antes = esp_log_level_get("*");
                esp_log_level_set("*", ESP_LOG_NONE);

                /* O `.pN` so existe da parte 2 em diante — a parte 1 mantem o
                 * nome de sempre (arquivo.h). O montar_caminhos do arquivo.c e
                 * static e nao se expoe so para andaime de bancada; o que este
                 * bloco precisa e de nao mentir sobre qual arquivo esta a ler. */
                char p[160], sufixo[8], pem[ASSINADOR_PEM_MAX];
                sufixo[0] = '\0';
                if (parte_l > 1) snprintf(sufixo, sizeof sufixo, ".p%u", parte_l);
                snprintf(p, sizeof p, "%s/%s_%s-%s_leituras%s.txt", SD_PONTO_MONTAGEM,
                         dia, s_cfg.hub_id, s_cfg.coletor_id, sufixo);
                despejar_selado(p, "ARQUIVO");
                sufixo[0] = '\0';
                if (parte_a > 1) snprintf(sufixo, sizeof sufixo, ".p%u", parte_a);
                snprintf(p, sizeof p, "%s/%s_%s-%s_alarmes%s.txt", SD_PONTO_MONTAGEM,
                         dia, s_cfg.hub_id, s_cfg.coletor_id, sufixo);
                despejar_selado(p, "ALARMES");
                if (assinador_pubkey_pem(pem, sizeof pem) == 0) {
                    printf("===PEM-INICIO===\n%s===PEM-FIM===\n", pem);
                }
                esp_log_level_set("*", antes);
            }
        }
#endif

        /* O intervalo vem do cadastro (1..86400, garantido no config_parse).
         * Zero so seria possivel antes do primeiro instantaneo, e uma volta em
         * falso a toda a velocidade paga-se em SPI e em cartao. */
        unsigned intervalo_s = s_cfg.intervalo_leitura_s ? s_cfg.intervalo_leitura_s : 60;
        int64_t intervalo_us = (int64_t)intervalo_s * 1000000;
        /* Re-armar quando o cadastro ENCURTA o intervalo: sem isto um prazo
         * marcado com o intervalo antigo continuava de pe, e passar de 3600 s
         * para 30 s so tinha efeito uma hora depois. */
        if (proxima_leitura_us > agora + intervalo_us) proxima_leitura_us = agora;

        if (agora >= proxima_leitura_us) {
            proxima_leitura_us = agora + intervalo_us;
            ciclo_de_leitura();
        }

        int respondendo; unsigned erros, latencia;
        leitor_estatistica(ENDERECO, &respondendo, &erros, &latencia);
        ui_diag_atualizar(ENDERECO, respondendo, erros, latencia);

        unsigned long sd_livre = 0;
        armazenamento_espaco_kb(&sd_livre, NULL);
        /* O `dia` nao e so decoracao da barra: o historico de alarmes carimba os
         * episodios com o que passar por aqui, e um episodio que atravesse a
         * meia-noite fica ambiguo so com a hora. */
        char dia_curto[8], hora[16];
        relogio_dia_curto(dia_curto, sizeof dia_curto);
        relogio_hora_curta(hora, sizeof hora);
        ui_atualizar_status(wifi_ligado(), mqtt_ligado(), armazenamento_montado(),
                            sd_livre, dia_curto, hora);

        ui_diag_atualizar_rede(wifi_ssid(), wifi_rssi(), mqtt_ligado(),
                               mqtt_motivo_falha(), armazenamento_montado(),
                               sd_livre, s_ultimo_selado,
                               (int)s_cfg.config_version, relogio_fonte());

        if (agora >= proximo_batimento_us) {
            proximo_batimento_us = agora + BATIMENTO_US;
            /* A versao do INSTANTANEO e nao a vigente: e esta que esta mesmo a
             * governar as leituras e o cabecalho do ficheiro aberto. Uma config
             * nova que so entra em vigor a meia-noite ainda nao esta aplicada, e
             * e por este numero que o Odoo ve esse drift.
             *
             * DE PROPOSITO, o unico publish que NAO passa pelo
             * config_identidade_completa(). A telemetria e o alarme sao medicao
             * e um coletor por configurar nao tem medicao nenhuma que valha;
             * isto e o BATIMENTO, e um coletor por configurar tem precisamente
             * de conseguir dizer que existe e que esta por configurar. Cala-lo
             * aqui deixava-o indistinguivel de um coletor morto — que e o
             * problema que o batimento existe para resolver. Nao "corrigir".
             *
             * SEM TESTE, e sabendo: os ARGUMENTOS desta chamada nao sao cobertos
             * por nada — trocar aqui a interna pela DMA passava despercebido, do
             * mesmo jeito que o `wifi_rssi()` ao lado ja passa hoje. Este bloco
             * vive dentro do laco infinito da tarefa, e o test_coleta_arquivo so
             * alcanca funcoes que possa chamar sozinho. O que a montagem do
             * payload faz com os dois numeros esta coberto byte a byte no
             * test_mqtt_payload; o que falta e so a ordem em que entram aqui.
             * A saida do cartao, essa, e coberta (registrar_heap_no_cartao). */
            mqtt_publicar_status(s_cfg.config_version,
                                 (unsigned long)(agora / 1000000),
                                 sd_livre, wifi_rssi(),
                                 (unsigned long)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
                                 (unsigned long)heap_caps_get_minimum_free_size(MALLOC_CAP_DMA));

            /*
             * A marca de agua da pilha, de 30 em 30 s e no log de sempre.
             *
             * O unico numero que havia (2304 bytes livres de 8192) vinha da
             * test_target_arquivo, medida numa tarefa SEM os frames do Modbus e
             * do leitor por baixo — um limite superior da folga, como o
             * ARQUITETURA.md §5 diz por escrito. Agora a mesma pilha carrega o
             * leitor, o detector, o formato, o assinador, o FatFs e a varredura
             * de orfaos, e a alternativa a medir era continuar a citar um numero
             * de outra coisa. Custa uma leitura de um contador que o FreeRTOS ja
             * mantem.
             */
            /*
             * A heap INTERNA e a DMA vao aqui pela mesma razao que a marca de
             * agua da pilha: sao as duas grandezas que, quando acabam, nao dao
             * erro nenhum de logica — dao um cartao que nao le e um Wi-Fi que
             * cai. Medido na bancada com o servidor de ficheiros a correr:
             * 4763 B de heap interna e 1103 B de DMA livres, com MINIMOS de
             * 1955 e 91. Nessa altura o driver do cartao ja falhava o
             * esp_dma_capable_malloc e o arquivo do dia deixava de abrir.
             * Quem baixar isto tem de olhar para os minimos, nao para o livre.
             */
            ESP_LOGI(TAG, "batimento: config v%u, pilha livre %u B, "
                          "heap int %u (min %u), DMA %u (min %u)",
                     s_cfg.config_version,
                     (unsigned)uxTaskGetStackHighWaterMark(NULL),
                     (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                     (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
                     (unsigned)heap_caps_get_free_size(MALLOC_CAP_DMA),
                     (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_DMA));
        }

        /* Prazo proprio, fora do batimento: as duas saidas da heap tem ritmos
         * diferentes de proposito (30 s para a rede, 5 min para o cartao), e
         * pendurar esta no `if` do batimento amarrava-as — mexer num intervalo
         * passava a mexer no outro sem que se visse. */
        registrar_heap_no_cartao(agora, &proximo_heap_log_us);

        if (agora >= proxima_sonda_sd_us) {
            proxima_sonda_sd_us = agora + SD_VERIFICA_US;
            (void)armazenamento_reavaliar();
        }
        /* A faixa e o buzzer alimentam-se TODOS OS CICLOS, e nao so na transicao
         * que o reavaliar devolve. A barra de estado ja se actualiza a cada
         * segundo a partir do armazenamento_montado(); se a faixa so mudasse na
         * transicao, as duas passavam a poder discordar — e a que discorda e a
         * que ninguem esta a olhar. Uma fonte, um ritmo.
         * As duas chamadas sao baratas e idempotentes. */
        {
            int sem_cartao = !armazenamento_montado();
            ui_aviso_sem_cartao(sem_cartao);
            aviso_sistema(sem_cartao, (uint32_t)(esp_timer_get_time() / 1000));
        }

        vTaskDelay(pdMS_TO_TICKS(PERIODO_MS));
    }
}

void coleta_iniciar(void) {
    /* ANTES do xTaskCreate, e nao dentro da tarefa: e este gancho que fecha os
     * descritores quando o cartao sai, e o unmount liberta o FIL por baixo
     * deles. Registado aqui nao ha janela nenhuma — nem a primeira volta do
     * laco — em que uma remocao apanhe o arquivo sem aviso. */
    armazenamento_ao_desmontar(largar_arquivos);

    /* 8192 e nao 4096, e o numero e MEDIDO. Esta tarefa percorre
     * formato_linha_* -> assinador_assinar_hash -> FatFs -> SPI numa so cadeia,
     * e so o assinador pediu ~3250 bytes de pico na T7
     * (uxTaskGetStackHighWaterMark deu 336 livres de 3584). Com 4096 nao sobrava
     * nada para o FatFs, cujo caminho de escrita e fundo.
     *
     * A medicao esta em test/test_target_arquivo: a suite corre numa tarefa com
     * este mesmo nome e este mesmo tamanho, exercita a cadeia inteira e imprime
     * a marca de agua no fim (linha "===PILHA==="). Baixar isto sem repetir essa
     * medicao e adivinhar. */
    xTaskCreate(tarefa_coleta, "coleta", 8192, NULL, 3, NULL);
}
