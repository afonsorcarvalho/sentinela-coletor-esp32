/*
 * COBERTURA DOS TESTES, ler antes de confiar: qual dos dois caminhos de
 * `assinador_iniciar` corre depende do HISTORICO DA PLACA. Numa placa que ja
 * tem chave, `carregar_do_nvs` corre sempre e `gerar_e_gravar` NUNCA e
 * executado pela suite — so o foi na primeira vez, numa placa virgem. Nao ha
 * como cobrir os dois na mesma corrida sem apagar o NVS, e apagar o NVS e
 * exactamente o que este ficheiro existe para evitar. Nao assumir que passar
 * a suite exercitou a geracao.
 *
 * PILHA, medido e nao estimado: com a suite de alvo inteira a correr na tarefa
 * do app_main (CONFIG_ESP_MAIN_TASK_STACK_SIZE=3584), o
 * uxTaskGetStackHighWaterMark ficou em 336 bytes livres — ou seja ~3 250 bytes
 * de pico. Inclui o pk_parse_public_key + pk_verify que so o teste faz, mas
 * mostra a ordem de grandeza: a T8 nao pode meter isto na tarefa de coleta com
 * 4096 e esperar que sobre alguma coisa. Confirmar com a marca de agua da
 * PROPRIA tarefa de coleta depois de a ligar.
 *
 * A REGRA de quando se pode gerar esta em crypto/assinador_regra.c, isolada de
 * proposito: e pura, e a tabela de verdade corre no host
 * (test/test_regra_assinador). Foi la que se apanharam os dois defeitos que a
 * suite de alvo nao via.
 *
 * O QUE CONTINUA POR TESTAR e nao e impossivel, e DESTRUTIVO: a recusa
 * completa com um blob realmente corrompido. Faz-se uma vez numa placa de
 * sucata — firmware descartavel que escreve lixo em "ec_priv", confirmar a
 * recusa e o ESP_LOGE. A identidade dessa placa fica perdida, que e o motivo
 * de ser uma placa de sucata.
 */
#include "crypto/assinador.h"

#include <stdio.h>
#include <string.h>

#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "mbedtls/ctr_drbg.h"
#include "mbedtls/ecdsa.h"
#include "mbedtls/ecp.h"
#include "mbedtls/entropy.h"
#include "mbedtls/pk.h"
#include "mbedtls/platform_util.h"
#include "mbedtls/sha256.h"
#include "nvs.h"
#include "nvs_flash.h"

#include "crypto/base64.h"

#define NVS_NAMESPACE "coletor"
#define NVS_CHAVE "ec_priv"
/* Marcador de "ja existiu uma chave". Ver assinador_iniciar: o NVS colapsa um
 * item com CRC errado em ESP_ERR_NVS_NOT_FOUND, portanto sem isto uma chave
 * CORROMPIDA e indistinguivel de uma chave AUSENTE — e a resposta a ausente e
 * gerar outra por cima, que destroi o ultimo vestigio da antiga. */
#define NVS_MARCA "ec_gen"

/* Uma P-256 em SEC1 DER da ~121 bytes; 256 cobre com folga sem valer a pena
 * medir. O DER SubjectPublicKeyInfo da 91. */
#define DER_PRIV_MAX 256
#define DER_PUB_MAX 160

static const char *TAG = "assinador";

static mbedtls_pk_context pk;
static mbedtls_entropy_context entropia;
static mbedtls_ctr_drbg_context drbg;
static int pronto;

/* CONFIG_MBEDTLS_THREADING_C esta desligado, portanto o mbedTLS nao se protege
 * a si proprio: `pk` e `drbg` sao estado mutavel partilhado, e o
 * mbedtls_pk_sign mexe no drbg (cegamento) mesmo com o nonce deterministico do
 * RFC 6979. Sem esta trava, a tela de configuracao a chamar assinador_iniciar()
 * enquanto a coleta esta dentro do mbedtls_pk_sign da use-after-free no par de
 * chaves ECP.
 * ponytail: uma trava para o modulo inteiro. As operacoes sao raras (uma
 * assinatura por ficheiro diario) e demoram poucos ms; se algum dia a coleta
 * ficar a espera da UI, separar em trava de leitura/escrita. */
static SemaphoreHandle_t trava;

/* O ESP-IDF ja liga o TRNG de hardware por tras do mbedtls_entropy_func. */
static int semear(void) {
    static int semeado;
    if (semeado) return 0;
    mbedtls_entropy_init(&entropia);
    mbedtls_ctr_drbg_init(&drbg);
    static const char ROTULO[] = "coletor-sentinela-ec";
    if (mbedtls_ctr_drbg_seed(&drbg, mbedtls_entropy_func, &entropia,
                              (const unsigned char *)ROTULO,
                              sizeof ROTULO - 1) != 0) {
        ESP_LOGE(TAG, "ctr_drbg sem entropia");
        return -1;
    }
    semeado = 1;
    return 0;
}

/* O que o NVS diz sobre a identidade. Preenchido mesmo quando a leitura falha —
 * e a distincao entre "abri e nao ha nada" e "nao consegui ver" que impede o
 * assinador de gerar uma chave por cima de outra. */
typedef struct {
    int abriu_ns;
    int tem_chave; /* o blob existe, mesmo que nao faca parse */
    int tem_marca;
} estado_nvs_t;

/* Carrega para `destino` (nunca para o `pk` global). */
static int carregar_do_nvs(mbedtls_pk_context *destino, estado_nvs_t *est) {
    est->abriu_ns = est->tem_chave = est->tem_marca = 0;

    nvs_handle_t h;
    esp_err_t eo = nvs_open(NVS_NAMESPACE, NVS_READONLY, &h);
    if (eo != ESP_OK) {
        /* NOT_FOUND = o namespace ainda nao existe, o que numa placa virgem E
         * saber que nao ha nada. Qualquer outro erro (ESP_ERR_NO_MEM, por ex.)
         * e "nao consegui ver", e ai nao se gera. */
        est->abriu_ns = (eo == ESP_ERR_NVS_NOT_FOUND);
        return -1;
    }
    est->abriu_ns = 1;

    unsigned char der[DER_PRIV_MAX];
    size_t n = sizeof der;
    esp_err_t e = nvs_get_blob(h, NVS_CHAVE, der, &n);
    est->tem_chave = (e == ESP_OK);
    uint8_t marca = 0;
    est->tem_marca = (nvs_get_u8(h, NVS_MARCA, &marca) == ESP_OK && marca);
    nvs_close(h);

    if (e != ESP_OK) return -1;
    int r = mbedtls_pk_parse_key(destino, der, n, NULL, 0,
                                 mbedtls_ctr_drbg_random, &drbg);
    /* O der tem a chave PRIVADA e vive na pilha da tarefa chamadora. O
     * esp_core_dump grava pilhas de tarefas, portanto um panico depois disto
     * embarcaria a chave no coredump, que se le pela serial. */
    mbedtls_platform_zeroize(der, sizeof der);
    return r == 0 ? 0 : -1;
}

/* Best-effort: se falhar, o arranque seguinte tenta outra vez. Nao ha nada a
 * fazer com o erro aqui — a chave esta boa, so a rede de seguranca e que ainda
 * nao esta armada. */
static void gravar_marca(void) {
    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h) != ESP_OK) return;
    esp_err_t e = nvs_set_u8(h, NVS_MARCA, 1);
    if (e == ESP_OK) nvs_commit(h);
    nvs_close(h);
    if (e == ESP_OK) ESP_LOGI(TAG, "marcador de identidade (%s) gravado", NVS_MARCA);
}

static int gerar_e_gravar(mbedtls_pk_context *destino) {
    if (mbedtls_pk_setup(destino, mbedtls_pk_info_from_type(MBEDTLS_PK_ECKEY)) != 0)
        return -1;
    if (mbedtls_ecp_gen_key(MBEDTLS_ECP_DP_SECP256R1, mbedtls_pk_ec(*destino),
                            mbedtls_ctr_drbg_random, &drbg) != 0)
        return -1;

    /* mbedtls_pk_write_key_der escreve no FIM do buffer e devolve o
     * comprimento; o inicio do DER e `der + sizeof der - n`. */
    unsigned char der[DER_PRIV_MAX];
    int n = mbedtls_pk_write_key_der(destino, der, sizeof der);
    if (n < 0) return -1;

    nvs_handle_t h;
    esp_err_t e = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h);
    if (e == ESP_OK) {
        e = nvs_set_blob(h, NVS_CHAVE, der + sizeof der - n, (size_t)n);
        /* A chave PRIMEIRO, a marca depois. Nao e atomico e nao ha como o ser:
         * o nvs_commit e um no-op (NVSHandleSimple::commit devolve ESP_OK e
         * nada mais; o nvs_api.cpp diz "no-op for now"), portanto cada set ja
         * foi para a flash sozinho. O que a ordem garante e a falha SEGURA: um
         * corte de energia no meio deixa chave-sem-marca, que o arranque
         * seguinte repara sozinho. A ordem inversa deixaria marca-sem-chave, e
         * isso trancava o aparelho fora de um enrolamento que nunca aconteceu. */
        if (e == ESP_OK) e = nvs_set_u8(h, NVS_MARCA, 1);
        if (e == ESP_OK) e = nvs_commit(h);
        nvs_close(h);
    }
    mbedtls_platform_zeroize(der, sizeof der); /* ver carregar_do_nvs */
    return e == ESP_OK ? 0 : -1;
}

int assinador_iniciar(void) {
    /* Idempotente, e devolve ESP_OK se ja estava. Sem isto o modulo depende de
     * alguem ter arrancado o NVS antes, e a ordem de arranque muda sem ninguem
     * reparar. Sem nvs_flash_erase no ramo de erro — nenhum sitio do firmware
     * o faz desde a T7, precisamente porque apagaria esta chave. */
    esp_err_t en = nvs_flash_init();
    if (en != ESP_OK) {
        /* NO_FREE_PAGES aqui e o aviso de que o NVS encheu — accionavel, e
         * invisivel se o colapsarmos num -1 generico mais abaixo. */
        ESP_LOGE(TAG, "nvs_flash_init: %s", esp_err_to_name(en));
    }

    /* A criacao da trava nao esta ela propria protegida: dois assinador_iniciar
     * em paralelo criariam duas. Nao e um bug hoje porque o cabeçalho exige que
     * esta funcao corra UMA VEZ no arranque, antes de existir outra tarefa que
     * lhe toque — e nada a chama ainda. Quem quebrar esse invariante tem de
     * trocar isto por um mutex estatico. */
    if (!trava) {
        trava = xSemaphoreCreateMutex();
        if (!trava) return -1;
    }
    xSemaphoreTake(trava, portMAX_DELAY);

    int r = -1;
    if (semear() == 0) {
        /* Contexto LOCAL: a chave que estiver a funcionar so morre depois de a
         * nova ter carregado bem. Sem isto, uma segunda chamada que falhasse a
         * carregar deixava a coleta sem chave em RAM e escrevia outra por cima
         * da que estava na flash. */
        mbedtls_pk_context nova;
        mbedtls_pk_init(&nova);
        estado_nvs_t est;

        if (carregar_do_nvs(&nova, &est) == 0) {
            r = 0;
            /* Auto-reparo, e nao um detalhe: o marcador so era escrito por
             * gerar_e_gravar, que numa placa que ja tinha chave nunca mais
             * corre. Sem isto, TODA a proteccao acima ficava inerte para
             * sempre em qualquer aparelho ja em campo — o unico estado que
             * interessa. Cobre tambem a chave gravada antes de o marcador
             * existir e o corte de energia entre os dois nvs_set. */
            if (!est.tem_marca) gravar_marca();
        } else if (assinador_deve_gerar(est.abriu_ns, est.tem_chave,
                                        est.tem_marca, pronto)) {
            if (gerar_e_gravar(&nova) == 0) {
                ESP_LOGW(TAG, "chave EC nova gerada e gravada no NVS");
                r = 0;
            }
        } else {
            ESP_LOGE(TAG,
                     "sem chave utilizavel e NAO posso gerar (ns=%d chave=%d "
                     "marca=%d pronto=%d): gerar aqui apagaria uma identidade "
                     "que pode existir. Re-enrolar no Odoo.",
                     est.abriu_ns, est.tem_chave, est.tem_marca, pronto);
            r = ASSINADOR_ERRO_IDENTIDADE_PERDIDA;
        }

        if (r == 0) {
            if (pronto) mbedtls_pk_free(&pk);
            pk = nova; /* transfere a posse; `nova` nao volta a ser usada */
            pronto = 1;
        } else {
            mbedtls_pk_free(&nova);
        }
    }

    xSemaphoreGive(trava);
    return r;
}

int assinador_assinar_hash(const char *hash_hex, char *sig_b64, size_t max) {
    if (!trava || !hash_hex || !sig_b64 || strlen(hash_hex) != 64) return -1;

    xSemaphoreTake(trava, portMAX_DELAY);
    int r = -1;
    if (pronto) {
        /* O digest e do TEXTO hex (64 bytes ASCII), nao dos 32 bytes que ele
         * representa — ver o cabecalho. */
        unsigned char digest[32];
        unsigned char der[MBEDTLS_ECDSA_MAX_LEN];
        size_t n = 0;
        if (mbedtls_sha256((const unsigned char *)hash_hex, 64, digest, 0) == 0 &&
            mbedtls_pk_sign(&pk, MBEDTLS_MD_SHA256, digest, sizeof digest, der,
                            sizeof der, &n, mbedtls_ctr_drbg_random, &drbg) == 0) {
            /* base64_encode devolve 0 e poe saida[0]='\0' se nao couber. */
            r = base64_encode(der, n, sig_b64, max) > 0 ? 0 : -1;
        }
    }
    xSemaphoreGive(trava);
    return r;
}

int assinador_pubkey_pem(char *saida, size_t max) {
    if (!trava || !saida) return -1;
    xSemaphoreTake(trava, portMAX_DELAY);
    int r = -1;
    if (pronto) {
        r = mbedtls_pk_write_pubkey_pem(&pk, (unsigned char *)saida, max) == 0
                ? 0
                : -1;
    }
    xSemaphoreGive(trava);
    return r;
}

int assinador_fingerprint(char saida[ASSINADOR_FP_MAX]) {
    if (!trava || !saida) return -1;
    xSemaphoreTake(trava, portMAX_DELAY);
    int r = -1;
    if (pronto) {
        unsigned char der[DER_PUB_MAX];
        int n = mbedtls_pk_write_pubkey_der(&pk, der, sizeof der);
        unsigned char digest[32];
        if (n > 0 &&
            mbedtls_sha256(der + sizeof der - n, (size_t)n, digest, 0) == 0) {
            for (int i = 0; i < 32; i++)
                snprintf(saida + i * 3, 4, i < 31 ? "%02X:" : "%02X", digest[i]);
            r = 0;
        }
    }
    xSemaphoreGive(trava);
    return r;
}
