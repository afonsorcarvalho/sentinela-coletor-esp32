#include "crypto/assinador.h"

#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "mbedtls/ctr_drbg.h"
#include "mbedtls/ecdsa.h"
#include "mbedtls/ecp.h"
#include "mbedtls/entropy.h"
#include "mbedtls/pk.h"
#include "mbedtls/sha256.h"
#include "nvs.h"
#include "nvs_flash.h"

#include "crypto/base64.h"

#define NVS_NAMESPACE "coletor"
#define NVS_CHAVE "ec_priv"

/* Uma P-256 em SEC1 DER da ~121 bytes; 256 cobre com folga sem valer a pena
 * medir. O DER SubjectPublicKeyInfo da 91. */
#define DER_PRIV_MAX 256
#define DER_PUB_MAX 160

static const char *TAG = "assinador";

static mbedtls_pk_context pk;
static mbedtls_entropy_context entropia;
static mbedtls_ctr_drbg_context drbg;
static int pronto;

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

static int carregar_do_nvs(void) {
    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &h) != ESP_OK) return -1;
    unsigned char der[DER_PRIV_MAX];
    size_t n = sizeof der;
    esp_err_t e = nvs_get_blob(h, NVS_CHAVE, der, &n);
    nvs_close(h);
    if (e != ESP_OK) return -1;
    return mbedtls_pk_parse_key(&pk, der, n, NULL, 0, mbedtls_ctr_drbg_random,
                                &drbg) == 0
               ? 0
               : -1;
}

static int gerar_e_gravar(void) {
    if (mbedtls_pk_setup(&pk, mbedtls_pk_info_from_type(MBEDTLS_PK_ECKEY)) != 0)
        return -1;
    if (mbedtls_ecp_gen_key(MBEDTLS_ECP_DP_SECP256R1, mbedtls_pk_ec(pk),
                            mbedtls_ctr_drbg_random, &drbg) != 0)
        return -1;

    /* mbedtls_pk_write_key_der escreve no FIM do buffer e devolve o
     * comprimento; o inicio do DER e `der + sizeof der - n`. */
    unsigned char der[DER_PRIV_MAX];
    int n = mbedtls_pk_write_key_der(&pk, der, sizeof der);
    if (n < 0) return -1;

    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h) != ESP_OK) return -1;
    esp_err_t e = nvs_set_blob(h, NVS_CHAVE, der + sizeof der - n, (size_t)n);
    if (e == ESP_OK) e = nvs_commit(h);
    nvs_close(h);
    return e == ESP_OK ? 0 : -1;
}

int assinador_iniciar(void) {
    /* Idempotente, e devolve ESP_OK se ja estava. Sem isto o modulo depende de
     * alguem ter arrancado o NVS antes (hoje e o ui_config), e a ordem de
     * arranque muda sem ninguem reparar. NAO faz o nvs_flash_erase que o
     * ui_config faz no ramo de erro: apagar aqui destruiria esta chave, e ela
     * nao se recupera. Se o NVS estiver mesmo em baixo, o nvs_open a seguir
     * falha e devolvemos -1. */
    nvs_flash_init();

    if (semear() != 0) return -1;

    if (pronto) mbedtls_pk_free(&pk);
    pronto = 0;
    mbedtls_pk_init(&pk);

    if (carregar_do_nvs() != 0) {
        /* Um parse falhado deixa o contexto sujo; recomecar do zero. */
        mbedtls_pk_free(&pk);
        mbedtls_pk_init(&pk);
        if (gerar_e_gravar() != 0) {
            mbedtls_pk_free(&pk);
            return -1;
        }
        ESP_LOGW(TAG, "chave EC nova gerada e gravada no NVS");
    }
    pronto = 1;
    return 0;
}

int assinador_assinar_hash(const char *hash_hex, char *sig_b64, size_t max) {
    if (!pronto || !hash_hex || strlen(hash_hex) != 64) return -1;

    /* O digest e do TEXTO hex (64 bytes ASCII), nao dos 32 bytes que ele
     * representa — ver o cabecalho. */
    unsigned char digest[32];
    if (mbedtls_sha256((const unsigned char *)hash_hex, 64, digest, 0) != 0)
        return -1;

    unsigned char der[MBEDTLS_ECDSA_MAX_LEN];
    size_t n = 0;
    if (mbedtls_pk_sign(&pk, MBEDTLS_MD_SHA256, digest, sizeof digest, der,
                        sizeof der, &n, mbedtls_ctr_drbg_random, &drbg) != 0)
        return -1;

    return base64_encode(der, n, sig_b64, max) > 0 ? 0 : -1;
}

int assinador_pubkey_pem(char *saida, size_t max) {
    if (!pronto) return -1;
    return mbedtls_pk_write_pubkey_pem(&pk, (unsigned char *)saida, max) == 0
               ? 0
               : -1;
}

int assinador_fingerprint(char saida[100]) {
    if (!pronto) return -1;
    unsigned char der[DER_PUB_MAX];
    int n = mbedtls_pk_write_pubkey_der(&pk, der, sizeof der);
    if (n < 0) return -1;

    unsigned char digest[32];
    if (mbedtls_sha256(der + sizeof der - n, (size_t)n, digest, 0) != 0)
        return -1;

    for (int i = 0; i < 32; i++)
        sprintf(saida + i * 3, i < 31 ? "%02X:" : "%02X", digest[i]);
    return 0;
}
