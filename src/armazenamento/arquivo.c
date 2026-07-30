/*
 * Arquivo diario assinado no cartao. Ver o cabecalho de arquivo.h para o
 * contrato; aqui ficam as decisoes de implementacao.
 */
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
 * ".parcial" + NUL = 132. */
#define CAMINHO_MAX 160

/* O cabecalho canonico maior possivel: rotulos fixos (~200) + 4 ids de 47 +
 * fingerprint de 95 + colunas de 155 + data/tz/firmware. Sobra folga de
 * proposito — formato_montar_cabecalho devolve -1 se nao couber, mas deixa o
 * buffer TRUNCADO (formato.h), e um cabecalho truncado semeia a cadeia errada
 * sem sintoma nenhum. */
#define CABECALHO_MAX 1024

/* Uma linha completa NO CARTAO: FORMATO_LINHA_MAX - 1 caracteres + '|' + a
 * assinatura em base64 + '\n' + NUL. */
#define LINHA_BUF (FORMATO_LINHA_MAX + ASSINADOR_SIG_B64_MAX + 2)

static const char *tipo_str(const arquivo_t *a) {
    return a->tipo == 1 ? "alarmes" : "leituras";
}

/*
 * `data_referencia`, `hub_id` e `coletor_id` viram NOME DE FICHEIRO, e o
 * formato.c so proibe '|', '\n' e '\r' — nada impede um '/' de transformar o
 * nome num caminho para outra directoria. O equivalente do lado do servidor e o
 * validar_segmento_path() do contrato/formato.py; sem ele aqui, um id vindo da
 * config do Odoo escolhia onde a prova era gravada.
 */
static int segmento_valido(const char *s) {
    if (!s || !*s) return 0;
    for (const char *p = s; *p; p++) {
        if (*p == '/' || *p == '\\' || *p == ':') return 0;
    }
    return strcmp(s, ".") != 0 && strcmp(s, "..") != 0;
}

static int montar_caminhos(const arquivo_t *a, const char *data,
                           char parcial[CAMINHO_MAX], char txt[CAMINHO_MAX]) {
    if (strlen(data) != 10) return -1;
    if (!segmento_valido(data) || !segmento_valido(a->hub_id) ||
        !segmento_valido(a->coletor_id)) return -1;
    int n = snprintf(parcial, CAMINHO_MAX, "%s/%s_%s-%s_%s.parcial",
                     SD_PONTO_MONTAGEM, data, a->hub_id, a->coletor_id, tipo_str(a));
    if (n < 0 || n >= CAMINHO_MAX) return -1;
    n = snprintf(txt, CAMINHO_MAX, "%s/%s_%s-%s_%s.txt",
                 SD_PONTO_MONTAGEM, data, a->hub_id, a->coletor_id, tipo_str(a));
    return (n < 0 || n >= CAMINHO_MAX) ? -1 : 0;
}

static int existe(const char *caminho) {
    struct stat st;
    return stat(caminho, &st) == 0;
}

/* fflush leva ao VFS, fsync leva ao cartao — os dois, como em sd.c. */
static int forcar_ao_cartao(FILE *f) {
    if (fflush(f) != 0) return -1;
    return fsync(fileno(f)) == 0 ? 0 : -1;
}

int arquivo_reparar_cauda(const char *caminho, char hash_atual[FORMATO_HASH_HEX],
                          unsigned *proximo_seq, unsigned *linhas_descartadas) {
    if (!caminho || !hash_atual || !proximo_seq || !linhas_descartadas) return -1;

    /* "r+" e nao "r": o ftruncate mais abaixo precisa do descritor aberto para
     * escrita, e abri-lo duas vezes deixaria uma janela entre ler e cortar. */
    FILE *f = fopen(caminho, "r+");
    if (!f) return -1;

    char cab[CABECALHO_MAX];
    char linha[LINHA_BUF];
    char h[FORMATO_HASH_HEX] = {0};
    size_t ncab = 0;
    int semeado = 0, no_corpo = 0;
    long inicio = 0, corte = -1;   /* `inicio` = offset da linha corrente */
    unsigned seq = 1, descartadas = 0;

    while (fgets(linha, sizeof linha, f)) {
        size_t n = strlen(linha);
        long avanco = (long)n;
        int completa = (n > 0 && linha[n - 1] == '\n');
        if (completa) linha[--n] = '\0';

        if (!no_corpo && linha[0] == '#') {
            /* O cabecalho canonico e tudo menos o hdr_sig — essa linha assina
             * justamente o canonico, portanto nao entra nele (formato.h §
             * formato_hash_seed). Depois de o corpo comecar, um '#' ja nao e
             * cabecalho: e rodape de uma selagem que ficou a meio, ou lixo. Nos
             * dois casos a resposta certa e cortar, e o validador do servidor
             * faz a mesma leitura (parse_arquivo para o corpo no primeiro '#'). */
            if (strncmp(linha, "# hdr_sig:", 10) != 0) {
                if (ncab + n + 1 >= sizeof cab) { fclose(f); return -1; }
                memcpy(cab + ncab, linha, n);
                ncab += n;
                cab[ncab++] = '\n';
            }
            inicio += avanco;
            continue;
        }

        if (!semeado) {
            if (ncab == 0) { fclose(f); return -1; }  /* sem cabecalho nao ha semente */
            cab[ncab] = '\0';
            formato_hash_seed(cab, h);
            semeado = 1;
        }
        no_corpo = 1;

        /* Uma linha sem '\n' e a ultima do ficheiro e ficou a meio: o sector foi
         * escrito e a energia foi-se antes do resto. Nao ha como a validar. */
        int ok = completa;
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
        inicio += avanco;
    }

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
        if (ncab == 0) { fclose(f); return -1; }
        cab[ncab] = '\0';
        formato_hash_seed(cab, h);
    }

    fclose(f);
    memcpy(hash_atual, h, FORMATO_HASH_HEX);
    *proximo_seq = seq;
    *linhas_descartadas = descartadas;
    return 0;
}

int arquivo_abrir(arquivo_t *a, const char *data_referencia) {
    if (!a || !data_referencia) return -1;

    char parcial[CAMINHO_MAX], txt[CAMINHO_MAX];
    if (montar_caminhos(a, data_referencia, parcial, txt) != 0) return -1;

    if (existe(txt)) {
        /* Um dia selado nao se reabre. Escrever um `.parcial` novo por cima
         * levaria a uma renomeacao final que ou falha (FatFs recusa o destino
         * existente) ou apaga o ficheiro assinado que ja la estava. */
        ESP_LOGE(TAG, "%s ja esta selado; nao se reabre o dia", txt);
        return -1;
    }

    if (a->f) { fclose(a->f); a->f = NULL; }

    if (existe(parcial)) {
        unsigned descartadas = 0;
        if (arquivo_reparar_cauda(parcial, a->hash, &a->seq, &descartadas) != 0) {
            ESP_LOGE(TAG, "nao consegui reparar %s", parcial);
            return -1;
        }
        if (descartadas) {
            ESP_LOGW(TAG, "retomada de %s descartou %u linha(s) de cauda",
                     parcial, descartadas);
        }
        a->f = fopen(parcial, "a");
        if (!a->f) return -1;
    } else {
        char fp[ASSINADOR_FP_MAX], cab[CABECALHO_MAX], sig[ASSINADOR_SIG_B64_MAX];
        if (assinador_fingerprint(fp) != 0) return -1;
        if (formato_montar_cabecalho(cab, sizeof cab, tipo_str(a), a->coletor_id,
                                     a->hub_id, fp, data_referencia, a->tz_offset,
                                     a->firmware, a->cliente_id, a->site_id) < 0) {
            ESP_LOGE(TAG, "cabecalho invalido ou grande demais");
            return -1;
        }
        /* A semente e sobre o cabecalho canonico, ANTES do hdr_sig — e o hdr_sig
         * que assina a semente, nao o contrario. Trocar a ordem produz um
         * ficheiro que o validador recusa inteiro, sem sintoma nenhum aqui. */
        formato_hash_seed(cab, a->hash);
        if (assinador_assinar_hash(a->hash, sig, sizeof sig) != 0) return -1;

        a->f = fopen(parcial, "w");
        if (!a->f) return -1;
        if (fprintf(a->f, "%s# hdr_sig: %s\n", cab, sig) < 0 ||
            forcar_ao_cartao(a->f) != 0) {
            fclose(a->f);
            a->f = NULL;
            return -1;
        }
        a->seq = 1;
    }

    memcpy(a->data_atual, data_referencia, 11);
    a->data_atual[10] = '\0';
    return 0;
}

int arquivo_registrar_linha(arquivo_t *a, const char *linha_sem_sig,
                            const char *hash_novo) {
    if (!a || !a->f || !linha_sem_sig || !hash_novo) return -1;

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

int arquivo_selar(arquivo_t *a) {
    if (!a || a->data_atual[0] == '\0') return -1;

    char parcial[CAMINHO_MAX], txt[CAMINHO_MAX];
    if (montar_caminhos(a, a->data_atual, parcial, txt) != 0) return -1;

    if (a->f) { fclose(a->f); a->f = NULL; }

    /* Reparar antes de selar, e nao confiar no estado em memoria: se o ultimo
     * fsync falhou, o registrar_linha nao avancou a->hash mas pode ter deixado
     * meia linha no cartao. Um rodape com o hash_final de memoria carimbaria um
     * valor que a cadeia do ficheiro nao produz — e o validador recusa o dia
     * inteiro, nao so a linha ma. */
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

    FILE *f = fopen(parcial, "a");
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
