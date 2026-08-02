/*
 * Arquivo diario assinado no cartao. Ver o cabecalho de arquivo.h para o
 * contrato; aqui ficam as decisoes de implementacao.
 *
 * A maquina de estados do arquivo_reparar_cauda e testada NO HOST
 * (test/test_arquivo_cauda) e nao so no alvo: os tres defeitos criticos que a
 * revisao encontrou eram todos de parsing de texto, todos reproduziveis em
 * segundos sem placa nenhuma. A suite de alvo fica com o que so o alvo tem.
 */
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "esp_log.h"

#include "armazenamento/arquivo.h"
#include "armazenamento/sd.h"
#include "contrato/formato.h"
#include "crypto/assinador.h"

static const char *TAG = "arquivo";

/* "/sdcard/" + data(10) + '_' + hub(47) + '-' + coletor(47) + "_leituras" +
 * ".p99" (o maior sufixo de parte, ver ARQUIVO_PARTES_MAX) + ".parcial" +
 * NUL = 136. Os ids nao passam disto porque vem de campos char[48] do
 * arquivo_t — o pior caso e sempre este, nunca maior. Ainda folgado dentro
 * dos 160. */
#define CAMINHO_MAX 160

/* Tecto de partes por dia. Cada parte nasce de uma anomalia — dia selado ou
 * falha de gravacao — portanto 99 num dia so ja e sinal de que ha outra coisa
 * partida. O teto existe para que uma anomalia em ciclo nao encha o
 * diretorio do cartao com milhares de arquivos de uma linha. */
#define ARQUIVO_PARTES_MAX 99

/* O cabecalho canonico maior possivel: rotulos fixos (~200) + 4 ids de 47 +
 * fingerprint de 95 + colunas de 155 + data/tz/firmware + o bloco da parte
 * (165, quando v4). Sobra folga de proposito — formato_montar_cabecalho
 * devolve -1 se nao couber, mas deixa o buffer TRUNCADO (formato.h), e um
 * cabecalho truncado semeia a cadeia errada sem sintoma nenhum. */
#define CABECALHO_MAX 1024

/* Uma linha completa NO CARTAO: FORMATO_LINHA_MAX - 1 caracteres + '|' + a
 * assinatura em base64 + '\n' + NUL. */
#define LINHA_BUF (FORMATO_LINHA_MAX + ASSINADOR_SIG_B64_MAX + 2)

/*
 * Modos BINARIOS em todo o lado ("rb+", "ab", "wb"). No alvo nao muda nada — o
 * FatFs nao traduz — mas no host o modo de texto trocaria '\n' por '\r\n' na
 * escrita e ao contrario na leitura, o que falsearia tanto os offsets do
 * `ftell` como o proprio teste que rejeita o '\r'. Os bytes do ficheiro SAO o
 * contrato; nenhuma camada pode mexer-lhes.
 */

static const char *tipo_str(const arquivo_t *a) {
    return a->tipo == 1 ? "alarmes" : "leituras";
}

/*
 * `data_referencia`, `hub_id` e `coletor_id` viram NOME DE FICHEIRO, e o
 * formato.c so proibe '|', '\n' e '\r' — nada impede um '/' de transformar o
 * nome num caminho para outra directoria. O equivalente do lado do servidor e o
 * validar_segmento_path() do contrato/formato.py, que recusa "", ".", "..",
 * '/' e '\'.
 *
 * DELTA CONHECIDO em relacao ao Python: recusamos tambem ':'. E deliberado — em
 * FAT ':' e separador de volume — e e mais ESTRITO, nunca mais permissivo,
 * portanto nao divide os dois lados: um id com ':' seria aceite la e recusado
 * aqui, o que e a direccao segura. Fica escrito para ser uma recusa conhecida e
 * nao uma surpresa.
 *
 * Nao cobre tudo, e nem tenta: `" * < > ?` continuam legais para o formato.c e
 * sao recusados pelo proprio f_open do FatFs, portanto um id assim falha ao
 * abrir em vez de falhar aqui. O erro aparece na mesma, so mais tarde.
 */
static int segmento_valido(const char *s) {
    if (!s || !*s) return 0;
    for (const char *p = s; *p; p++) {
        if (*p == '/' || *p == '\\' || *p == ':') return 0;
    }
    return strcmp(s, ".") != 0 && strcmp(s, "..") != 0;
}

static int montar_caminhos(const arquivo_t *a, const char *data, unsigned parte,
                           char parcial[CAMINHO_MAX], char txt[CAMINHO_MAX]) {
    if (strlen(data) != 10) return -1;
    if (parte == 0 || parte > ARQUIVO_PARTES_MAX) return -1;
    if (!segmento_valido(data) || !segmento_valido(a->hub_id) ||
        !segmento_valido(a->coletor_id)) return -1;

    /* A parte 1 nao leva sufixo NENHUM: o dia comum tem de continuar a produzir
     * o mesmo nome de sempre, senao o Hub e o FTP passam a ver um arquivo novo
     * onde nada de novo aconteceu.
     *
     * sufixo[8]: ".p" + o maior `parte` (99, o teto de ARQUIVO_PARTES_MAX, 2
     * digitos) + NUL = 5 bytes. Os 8 sao folga de proposito, como no
     * bloco[192] do formato.c: se um dia o teto subir para 999 o buffer
     * aguenta sem que alguem tenha de refazer a conta. O guard de truncamento
     * abaixo fica por isso INATINGIVEL por construcao — `parte` ja chegou
     * aqui limitado a 99 pelo guard de cima — mas mede-se na mesma em vez de
     * confiar de olho. */
    char sufixo[8];
    if (parte == 1) {
        sufixo[0] = '\0';
    } else if (snprintf(sufixo, sizeof sufixo, ".p%u", parte) >= (int)sizeof sufixo) {
        return -1;
    }

    int n = snprintf(parcial, CAMINHO_MAX, "%s/%s_%s-%s_%s%s.parcial",
                     SD_PONTO_MONTAGEM, data, a->hub_id, a->coletor_id,
                     tipo_str(a), sufixo);
    if (n < 0 || n >= CAMINHO_MAX) return -1;
    n = snprintf(txt, CAMINHO_MAX, "%s/%s_%s-%s_%s%s.txt",
                 SD_PONTO_MONTAGEM, data, a->hub_id, a->coletor_id,
                 tipo_str(a), sufixo);
    return (n < 0 || n >= CAMINHO_MAX) ? -1 : 0;
}

/*
 * 1 existe, 0 nao existe, -1 NAO SE SABE.
 *
 * O terceiro caso nao e preciosismo: o `stat` devolve -1 tanto para ENOENT como
 * para um erro de leitura da directoria (o FR_DISK_ERR do FatFs chega assim), e
 * tomar o segundo pelo primeiro manda o arquivo_abrir pelo ramo de CRIACAO —
 * um fopen(...,"wb") por cima de um dia inteiro de prova assinada. Pouco
 * provavel, custo ilimitado.
 */
static int existe(const char *caminho) {
    struct stat st;
    if (stat(caminho, &st) == 0) return 1;
    return errno == ENOENT ? 0 : -1;
}

/* fflush leva ao VFS, fsync leva ao cartao — os dois, como em sd.c. */
static int forcar_ao_cartao(FILE *f) {
    if (fflush(f) != 0) return -1;
    return fsync(fileno(f)) == 0 ? 0 : -1;
}

int arquivo_reparar_cauda(const char *caminho, char hash_atual[FORMATO_HASH_HEX],
                          unsigned *proximo_seq, unsigned *linhas_descartadas) {
    if (!caminho || !hash_atual || !proximo_seq || !linhas_descartadas) return -1;

    /* "rb+" e nao "rb": o ftruncate precisa do descritor aberto para escrita, e
     * abri-lo duas vezes deixaria uma janela entre ler e cortar. */
    FILE *f = fopen(caminho, "rb+");
    if (!f) return -1;

    char cab[CABECALHO_MAX];
    char linha[LINHA_BUF];
    char h[FORMATO_HASH_HEX] = {0};
    size_t ncab = 0;
    int viu_hdr_sig = 0, semeado = 0;
    long corte = -1;
    unsigned seq = 1, descartadas = 0;

    /* `inicio` = offset do principio da linha corrente, e vem do ftell e nao de
     * somar strlen: um NUL embutido numa linha encurtaria a soma e o corte
     * cairia antes do sitio certo. */
    for (long inicio = ftell(f); fgets(linha, sizeof linha, f); inicio = ftell(f)) {
        size_t n = strlen(linha);
        int completa = (n > 0 && linha[n - 1] == '\n');
        if (completa) linha[--n] = '\0';

        if (!viu_hdr_sig) {
            /* Uma linha de cabecalho rasgada (sem '\n'), ou corpo antes de
             * haver hdr_sig, quer dizer que a CRIACAO do ficheiro foi
             * interrompida. Nao ha cabecalho para semear a cadeia. */
            if (!completa || linha[0] != '#') { corte = inicio; break; }

            if (strncmp(linha, "# hdr_sig:", 10) == 0) {
                /* O `# hdr_sig:` E o terminador do cabecalho — e a ultima linha
                 * que o arquivo_abrir escreve, e nada depois dela e cabecalho.
                 *
                 * Sem esta regra bastava um ficheiro com ZERO linhas de corpo
                 * para o proprio rodape ser dobrado para dentro do cabecalho
                 * canonico e envenenar a semente. Nao e um caso raro de queda de
                 * energia: e o arquivo de ALARMES SEM EVENTOS, que o contrato
                 * manda selar todos os dias. */
                viu_hdr_sig = 1;
                continue;
            }

            /* O canonico e tudo menos o hdr_sig: e ele que assina o canonico,
             * portanto nao entra nele (formato.h § formato_hash_seed). */
            if (ncab + n + 1 >= sizeof cab) { fclose(f); return -1; }
            memcpy(cab + ncab, linha, n);
            ncab += n;
            cab[ncab++] = '\n';
            continue;
        }

        if (!semeado) {
            if (ncab == 0) { corte = inicio; break; }  /* so hdr_sig, sem cabecalho */
            cab[ncab] = '\0';
            formato_hash_seed(cab, h);
            semeado = 1;
        }

        /* Uma linha sem '\n' e a ultima do ficheiro e ficou a meio: o sector foi
         * escrito e a energia foi-se antes do resto. Nao ha como a validar. */
        int ok = completa;

        /* Nada do que este modulo escreve no CORPO leva '\r', e um que apareca
         * pega-se ao campo `sig` — a linha e recusada pelo servidor, que le os
         * bytes do cartao e nao a nossa versao deles. Por isso nao se limpa em
         * silencio (limpa-lo fazia a linha passar AQUI e continuar recusada la);
         * corta-se, que e o que deixa valido o que sobra.
         *
         * SO NO CORPO. No cabecalho um '\r' fica dentro da regiao hasheada dos
         * dois lados — o criar() semeou sobre esses bytes e isto reconstroi os
         * mesmos — portanto a cadeia esta intacta e nao ha nada a ganhar. Esta
         * verificacao chegou a correr antes do ramo do cabecalho, e nessa
         * posicao um '\r' vindo de um campo de config (o formato.c so valida os
         * quatro ids) apagava um dia inteiro de leituras assinadas a cada
         * reabertura. Limpar o '\r' e trabalho da validacao de config, na T11. */
        if (ok && memchr(linha, '\r', n)) ok = 0;

        if (ok) {
            /* Separar os dois ultimos campos, como o rsplit("|", 2) da
             * referencia: o penultimo e o hash, o ultimo e a assinatura. */
            char *psig = strrchr(linha, '|');
            char *phash = NULL;
            if (psig) { *psig = '\0'; phash = strrchr(linha, '|'); }
            if (!phash) {
                ok = 0;                       /* menos de dois '|': nao e linha nossa */
            } else {
                *phash = '\0';                /* `linha` fica a ser o sem_hash */
                char esperado[FORMATO_HASH_HEX];
                formato_encadear(h, linha, esperado);
                if (strcmp(esperado, phash + 1) != 0) {
                    ok = 0;
                } else {
                    memcpy(h, esperado, sizeof esperado);
                    seq++;
                }
            }
        }
        if (!ok) { corte = inicio; break; }
    }

    /* Sem um `# hdr_sig:` inteiro nao ha cabecalho de onde tirar a semente, e
     * nao ha nada verificavel no ficheiro (o arquivo_abrir so devolve depois de
     * o hdr_sig estar gravado, portanto nenhuma linha pode existir a frente
     * dele). Nao truncar: quem chama recria. */
    if (!viu_hdr_sig || ncab == 0) { fclose(f); return ARQUIVO_ERRO_SEM_CABECALHO; }

    if (corte >= 0) {
        /* A contagem e so para o log — o que importa e o corte. Um bloco de lixo
         * maior do que LINHA_BUF conta como varias linhas; nao vale mais codigo. */
        descartadas = 1;
        while (fgets(linha, sizeof linha, f)) {
            size_t n = strlen(linha);
            descartadas++;
            if (n == 0 || linha[n - 1] != '\n') break;   /* cauda sem '\n' final */
        }
        if (fflush(f) != 0 || ftruncate(fileno(f), corte) != 0 ||
            fsync(fileno(f)) != 0) {
            fclose(f);
            return -1;
        }
    }

    /* Ficheiro so com cabecalho: o laco acabou sem chegar a nenhuma linha. */
    if (!semeado) {
        cab[ncab] = '\0';
        formato_hash_seed(cab, h);
    }

    fclose(f);
    memcpy(hash_atual, h, FORMATO_HASH_HEX);
    *proximo_seq = seq;
    *linhas_descartadas = descartadas;
    return 0;
}

/*
 * Poe um `.parcial` que nao se consegue ler de lado, em vez de escrever por
 * cima dele.
 *
 * ESTE MODULO NAO APAGA UM FICHEIRO QUE NAO CONSEGUE PROVAR QUE NAO VALE NADA.
 * O `ARQUIVO_ERRO_SEM_CABECALHO` diz que nao ha cabecalho de onde tirar a
 * semente — nao diz que o ficheiro esta vazio. Um byte trocado no '#' da
 * primeira linha produz o mesmo erro num ficheiro cheio de linhas assinadas, e
 * o ramo de criacao fazia-lhe fopen(..., "wb") por cima. Assim a prova fica no
 * cartao para alguem olhar, e o dia arranca de novo na mesma.
 *
 * ponytail: guarda-se UM, o anterior e substituido. Sem isso um defeito que se
 * repita enche o cartao de restos, e o segundo resto nunca disse nada que o
 * primeiro nao dissesse.
 */
static int guardar_de_parte(const char *parcial) {
    char aparte[CAMINHO_MAX];
    int n = snprintf(aparte, sizeof aparte, "%s.corrompido", parcial);
    if (n < 0 || n >= CAMINHO_MAX) return -1;
    remove(aparte);                    /* o f_rename recusa destino existente */
    if (rename(parcial, aparte) != 0) {
        ESP_LOGE(TAG, "%s sem cabecalho e nao consegui po-lo de parte", parcial);
        return -1;
    }
    ESP_LOGW(TAG, "%s sem cabecalho completo; guardado como %s", parcial, aparte);
    return 0;
}

/* Escreve cabecalho canonico + hdr_sig num `.parcial` novo e deixa-o aberto. */
static int criar(arquivo_t *a, const char *parcial, const char *data_referencia) {
    char fp[ASSINADOR_FP_MAX], cab[CABECALHO_MAX], sig[ASSINADOR_SIG_B64_MAX];
    if (assinador_fingerprint(fp) != 0) return -1;
    if (formato_montar_cabecalho(cab, sizeof cab, tipo_str(a), a->coletor_id,
                                 a->hub_id, fp, data_referencia, a->tz_offset,
                                 a->firmware, a->cliente_id, a->site_id,
                                 1, 1, NULL, FORMATO_ORIGEM_NORMAL) < 0) {
        ESP_LOGE(TAG, "cabecalho invalido ou grande demais");
        return -1;
    }
    /* A semente e sobre o cabecalho canonico, ANTES do hdr_sig — e o hdr_sig
     * que assina a semente, nao o contrario. Trocar a ordem produz um ficheiro
     * que o validador recusa inteiro, sem sintoma nenhum aqui. */
    formato_hash_seed(cab, a->hash);
    if (assinador_assinar_hash(a->hash, sig, sizeof sig) != 0) return -1;

    a->f = fopen(parcial, "wb");
    if (!a->f) return -1;
    if (fprintf(a->f, "%s# hdr_sig: %s\n", cab, sig) < 0 ||
        forcar_ao_cartao(a->f) != 0) {
        fclose(a->f);
        a->f = NULL;
        return -1;
    }
    a->seq = 1;
    return 0;
}

int arquivo_abrir(arquivo_t *a, const char *data_referencia) {
    if (!a || !data_referencia) return -1;

    /* 1 fixo por agora: a Task 4 troca pelo numero real da parte que a
     * viragem do dia decidiu abrir. */
    char parcial[CAMINHO_MAX], txt[CAMINHO_MAX];
    if (montar_caminhos(a, data_referencia, 1, parcial, txt) != 0) return -1;

    int ha_txt = existe(txt);
    if (ha_txt < 0) { ESP_LOGE(TAG, "nao consegui ler a directoria de %s", txt); return -1; }
    if (ha_txt) {
        /* Um dia selado nao se reabre. Escrever um `.parcial` novo por cima
         * levaria a uma renomeacao final que ou falha ou apaga o ficheiro
         * assinado que ja la estava. */
        ESP_LOGW(TAG, "%s ja esta selado; nao se reabre o dia", txt);
        return ARQUIVO_JA_SELADO;
    }

    int ha_parcial = existe(parcial);
    if (ha_parcial < 0) {
        ESP_LOGE(TAG, "nao consegui ler a directoria de %s", parcial);
        return -1;
    }

    arquivo_fechar(a);

    int r = ARQUIVO_ERRO_SEM_CABECALHO;   /* sem `.parcial`, o caminho e criar */
    if (ha_parcial) {
        unsigned descartadas = 0;
        r = arquivo_reparar_cauda(parcial, a->hash, &a->seq, &descartadas);
        if (r != 0 && r != ARQUIVO_ERRO_SEM_CABECALHO) {
            ESP_LOGE(TAG, "nao consegui reparar %s", parcial);
            return -1;
        }
        if (descartadas) {
            ESP_LOGW(TAG, "retomada de %s descartou %u linha(s) de cauda",
                     parcial, descartadas);
        }
        if (r == ARQUIVO_ERRO_SEM_CABECALHO && guardar_de_parte(parcial) != 0) {
            return -1;
        }
    }

    if (r == 0) {
        a->f = fopen(parcial, "ab");
        if (!a->f) return -1;
    } else if (criar(a, parcial, data_referencia) != 0) {
        return -1;
    }

    memcpy(a->data_atual, data_referencia, 11);
    a->data_atual[10] = '\0';
    return 0;
}

int arquivo_registrar_linha(arquivo_t *a, const char *linha_sem_sig,
                            const char *hash_novo) {
    if (!a || !a->f || !linha_sem_sig || !hash_novo) return -1;
    /* Como o armazenamento_anexar_linha (sd.c): com o cartao fora, o descritor
     * que temos ja foi libertado por baixo pelo esp_vfs_fat_sdcard_unmount que o
     * armazenamento_reavaliar chama, e escrever por ele e escrever no vazio. */
    if (!armazenamento_montado()) return -1;

    char sig[ASSINADOR_SIG_B64_MAX];
    if (assinador_assinar_hash(hash_novo, sig, sizeof sig) != 0) return -1;

    if (fprintf(a->f, "%s|%s\n", linha_sem_sig, sig) < 0) return -1;
    if (forcar_ao_cartao(a->f) != 0) return -1;

    /* So DEPOIS do fsync. Se a gravacao falhou, a cadeia em memoria nao pode
     * seguir em frente sem o cartao — a linha seguinte encadearia a partir de um
     * elo que nao existe no ficheiro, e o dia inteiro seria recusado. */
    memcpy(a->hash, hash_novo, FORMATO_HASH_HEX - 1);
    a->hash[FORMATO_HASH_HEX - 1] = '\0';
    a->seq++;
    return 0;
}

int arquivo_fechar(arquivo_t *a) {
    if (!a || !a->f) return 0;
    int r = fclose(a->f) == 0 ? 0 : -1;
    a->f = NULL;
    return r;
}

int arquivo_selar(arquivo_t *a) {
    if (!a || a->data_atual[0] == '\0') return -1;

    /* 1 fixo por agora: Task 4 troca por a->parte. Selar a parte 1 quando a
     * aberta e outra renomearia o arquivo errado. */
    char parcial[CAMINHO_MAX], txt[CAMINHO_MAX];
    if (montar_caminhos(a, a->data_atual, 1, parcial, txt) != 0) return -1;

    arquivo_fechar(a);

    /* Reparar antes de selar, e nao confiar no estado em memoria: se o ultimo
     * fsync falhou, o registrar_linha nao avancou a->hash mas pode ter deixado
     * meia linha no cartao. Um rodape com o hash_final de memoria carimbaria um
     * valor que a cadeia do ficheiro nao produz — e o validador recusa o dia
     * inteiro, nao so a linha ma.
     *
     * E tambem o que impede rodapes empilhados: se um selar anterior gravou o
     * rodape mas nao chegou a renomear, esse rodape e cauda depois do
     * `# hdr_sig:` e sai daqui truncado antes de se escrever o novo. */
    unsigned descartadas = 0;
    if (arquivo_reparar_cauda(parcial, a->hash, &a->seq, &descartadas) != 0) {
        ESP_LOGE(TAG, "nao consegui reparar %s antes de selar", parcial);
        return -1;
    }
    if (descartadas) {
        ESP_LOGW(TAG, "selagem de %s descartou %u linha(s) de cauda",
                 parcial, descartadas);
    }

    char sig[ASSINADOR_SIG_B64_MAX], rodape[FORMATO_RODAPE_MAX];
    if (assinador_assinar_hash(a->hash, sig, sizeof sig) != 0) return -1;
    if (formato_rodape(rodape, sizeof rodape, a->seq - 1, a->hash, sig,
                       a->tipo == 1 ? "total_eventos" : "total_linhas") < 0) return -1;

    FILE *f = fopen(parcial, "ab");
    if (!f) return -1;
    int falhou = (fputs(rodape, f) < 0) || (forcar_ao_cartao(f) != 0);
    fclose(f);
    if (falhou) return -1;

    if (rename(parcial, txt) != 0) {
        ESP_LOGE(TAG, "rodape gravado mas rename %s -> %s falhou", parcial, txt);
        return -1;
    }
    ESP_LOGI(TAG, "selado %s com %u linha(s)", txt, a->seq - 1);
    a->data_atual[0] = '\0';
    return 0;
}

/*
 * Quantos dias por selar se levam de uma vez. Oito sao mais de uma semana de
 * quedas de energia seguidas sem ninguem ir la; o que passar disso fica para o
 * arranque seguinte, e o log diz que ficou.
 */
#define ORFAOS_MAX 8

/* "AAAA-MM-DD" a olho: so a FORMA, nao o calendario. Chega para nao gastar um
 * lugar da lista com um `.parcial` que nao e nosso. */
static int eh_data(const char *s) {
    for (int i = 0; i < 10; i++) {
        if (i == 4 || i == 7) {
            if (s[i] != '-') return 0;
        } else if (s[i] < '0' || s[i] > '9') {
            return 0;
        }
    }
    return 1;
}

int arquivo_selar_orfaos(const arquivo_t *modelo, const char *data_hoje) {
    if (!modelo || !data_hoje || strlen(data_hoje) != 10) return -1;

    DIR *d = opendir(SD_PONTO_MONTAGEM);
    if (!d) {
        ESP_LOGE(TAG, "nao consegui abrir %s para varrer orfaos", SD_PONTO_MONTAGEM);
        return -1;
    }

    /*
     * Duas passagens, e a razao e o FatFs: selar RENOMEIA, e mexer na
     * directoria a meio de um readdir e comportamento por conta da casa. Aqui
     * so se recolhem DATAS; a selagem vem depois, com a directoria quieta.
     *
     * A data e os 10 primeiros caracteres do nome. Nao se tenta ler mais nada
     * dele — o segmento `<hub>-<coletor>` e ambiguo porque os dois ids podem
     * conter '-' (arquivo.h). Quem decide se o ficheiro e nosso e o
     * montar_caminhos, na segunda passagem: se o caminho que ELE monta existir,
     * o ficheiro e nosso; se nao, nao e, e nem se lhe toca.
     */
    char dias[ORFAOS_MAX][11];
    int n_dias = 0, de_fora = 0;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        const char *nome = e->d_name;
        size_t n = strlen(nome);
        if (n < 11 || nome[10] != '_' || strcmp(nome + n - 8, ".parcial") != 0) continue;

        char data[11];
        memcpy(data, nome, 10);
        data[10] = '\0';
        /* Tem de PARECER uma data. Sem isto qualquer `.parcial` de outra coisa
         * com 10 caracteres antes do '_' gastava um dos ORFAOS_MAX lugares e
         * podia empurrar um dia mesmo por selar para o arranque seguinte. */
        if (!eh_data(data)) continue;
        /* O dia de hoje esta a ser escrito neste instante: sela-lo aqui punha o
         * `.txt` no lugar e o arquivo_abrir passava a devolver ARQUIVO_JA_SELADO
         * para o resto do dia — ou seja, a varredura de recuperacao apagava a
         * coleta do proprio dia. */
        if (strcmp(data, data_hoje) == 0) continue;

        int repetido = 0;
        for (int i = 0; i < n_dias; i++) {
            if (strcmp(dias[i], data) == 0) { repetido = 1; break; }
        }
        if (repetido) continue;
        if (n_dias == ORFAOS_MAX) { de_fora++; continue; }
        memcpy(dias[n_dias++], data, 11);
    }
    closedir(d);
    if (de_fora) {
        /* FICHEIROS, nao dias: um dia com leituras e alarmes conta duas vezes
         * aqui. O numero serve para dizer "ficou coisa por selar", nao para
         * contar dias. */
        ESP_LOGW(TAG, "mais de %d dias por selar; %d ficheiro(s) ficam para o "
                      "proximo arranque", ORFAOS_MAX, de_fora);
    }

    int selados = 0;
    for (int i = 0; i < n_dias; i++) {
        for (int tipo = 0; tipo < 2; tipo++) {
            arquivo_t a = *modelo;
            a.f = NULL;                    /* nunca herdar o descritor do modelo */
            a.tipo = tipo;
            /* 1 fixo por agora: esta varredura ainda nao sabe procurar partes
             * 2+ de um dia orfao. Fica para quando a Task 4 der ao coletor a
             * capacidade de as abrir de verdade. */
            char parcial[CAMINHO_MAX], txt[CAMINHO_MAX];
            if (montar_caminhos(&a, dias[i], 1, parcial, txt) != 0) continue;
            if (existe(parcial) != 1) continue;   /* de outro coletor, ou nao ha */
            memcpy(a.data_atual, dias[i], 11);
            if (arquivo_selar(&a) == 0) {
                selados++;
            } else {
                ESP_LOGE(TAG, "orfao %s ficou por selar", parcial);
            }
        }
    }
    return selados;
}
