/*
 * COBERTURA DOS TESTES, ler antes de confiar: qual dos dois caminhos de
 * `assinador_iniciar` corre depende do HISTORICO DA PLACA. Numa placa que ja
 * tem chave, `carregar_do_nvs` corre sempre e `gerar_e_gravar` NUNCA e
 * executado pela suite — so o foi na primeira vez, numa placa virgem. Nao ha
 * como cobrir os dois na mesma corrida sem apagar o NVS, e apagar o NVS e
 * exactamente o que este ficheiro existe para evitar. Nao assumir que passar
 * a suite exercitou a geracao.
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

/* Carrega para `destino` (nunca para o `pk` global). `havia_marca` diz se o NVS
 * afirma que ja existiu uma chave, e e valido mesmo quando a leitura falha. */
static int carregar_do_nvs(mbedtls_pk_context *destino, int *havia_marca) {
    *havia_marca = 0;

    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &h) != ESP_OK) return -1;

    unsigned char der[DER_PRIV_MAX];
    size_t n = sizeof der;
    esp_err_t e = nvs_get_blob(h, NVS_CHAVE, der, &n);
    uint8_t marca = 0;
    *havia_marca = (nvs_get_u8(h, NVS_MARCA, &marca) == ESP_OK && marca);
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
        /* Chave e marca no MESMO commit: se a marca sobrevivesse sozinha, o
         * arranque seguinte recusaria uma identidade que nunca chegou a nascer. */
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
     * reparar. NAO faz o nvs_flash_erase que o resto do codigo faz no ramo de
     * erro: apagar aqui destruiria esta chave, e ela nao se recupera. */
    esp_err_t en = nvs_flash_init();
    if (en != ESP_OK) {
        /* NO_FREE_PAGES aqui e o aviso de que o NVS encheu — accionavel, e
         * invisivel se o colapsarmos num -1 generico mais abaixo. */
        ESP_LOGE(TAG, "nvs_flash_init: %s", esp_err_to_name(en));
    }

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
        int havia_marca = 0;

        if (carregar_do_nvs(&nova, &havia_marca) == 0) {
            r = 0;
        } else if (havia_marca || pronto) {
            /* Ja existiu (ou ainda existe em RAM) uma chave. Nao se gera outra
             * por cima: isso apagaria a identidade em vez de a recuperar. */
            ESP_LOGE(TAG,
                     "chave EC ilegivel mas o NVS diz que ja existiu: identidade "
                     "perdida. NAO gerei outra por cima — re-enrolar no Odoo.");
            r = ASSINADOR_ERRO_IDENTIDADE_PERDIDA;
        } else if (gerar_e_gravar(&nova) == 0) {
            ESP_LOGW(TAG, "chave EC nova gerada e gravada no NVS");
            r = 0;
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
