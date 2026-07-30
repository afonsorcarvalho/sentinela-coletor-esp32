/* Testes do assinador ECDSA. Correm NO ALVO (env:coletor) porque dependem de
 * mbedTLS e do NVS, que nao existem no env:native.
 *
 * NUNCA chamar nvs_flash_erase() aqui: apagaria a chave privada do coletor (que
 * nao se recupera), as credenciais de WiFi e o PIN da tela de configuracao. */
#include <stdio.h>
#include <string.h>
#include <unity.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include "crypto/assinador.h"
#include "crypto/base64.h"

void setUp(void) {}
void tearDown(void) {}

static const char *HASH =
    "5cb25d3c4cd967bb566bce1a9d3ca5bb50ab0949048dbade5443ebf13edc29a9";
static const char *OUTRO_HASH =
    "0000000000000000000000000000000000000000000000000000000000000000";

void test_inicia_e_gera_chave(void) {
    TEST_ASSERT_EQUAL_INT(0, assinador_iniciar());
}

void test_pubkey_sai_em_pem(void) {
    char pem[512];
    TEST_ASSERT_EQUAL_INT(0, assinador_pubkey_pem(pem, sizeof pem));
    TEST_ASSERT_NOT_NULL(strstr(pem, "-----BEGIN PUBLIC KEY-----"));
    TEST_ASSERT_NOT_NULL(strstr(pem, "-----END PUBLIC KEY-----"));
}

void test_fingerprint_tem_formato_de_octetos(void) {
    char fp[100];
    TEST_ASSERT_EQUAL_INT(0, assinador_fingerprint(fp));
    TEST_ASSERT_EQUAL_UINT(95, strlen(fp));   /* 32 octetos hex + 31 ':' */
    TEST_ASSERT_EQUAL_CHAR(':', fp[2]);
}

void test_assinatura_decodifica_para_der_de_ecdsa(void) {
    char sig[256];
    uint8_t der[128];
    TEST_ASSERT_EQUAL_INT(0, assinador_assinar_hash(HASH, sig, sizeof sig));
    TEST_ASSERT_GREATER_THAN_UINT(80, strlen(sig));
    size_t n = base64_decode(sig, der, sizeof der);
    TEST_ASSERT_GREATER_THAN_UINT(68, n);          /* DER de P-256: 70..72 bytes */
    TEST_ASSERT_LESS_THAN_UINT(73, n);
    TEST_ASSERT_EQUAL_HEX8(0x30, der[0]);          /* SEQUENCE */
    TEST_ASSERT_EQUAL_UINT(n - 2, der[1]);         /* comprimento declarado */
}

/*
 * A forma e estavel, o valor nao e arbitrario.
 *
 * O ESP-IDF liga CONFIG_MBEDTLS_ECDSA_DETERMINISTIC por default, portanto o
 * nonce vem do RFC 6979 (HMAC-DRBG sobre chave+digest) e nao do TRNG: duas
 * assinaturas do MESMO hash sao BYTE A BYTE IGUAIS, de propria construcao. Isso
 * e mais seguro num MCU, nao menos — o modo de falha catastrofico do ECDSA e
 * reutilizar um nonce, e um RNG morto ao arranque provoca exactamente isso.
 * Com o RFC 6979 nao ha RNG na assinatura para morrer.
 *
 * Por isso o teste que faz sentido aqui nao e "duas assinaturas diferem" (seria
 * falso), e sim: iguais para o mesmo hash, DIFERENTES para hashes diferentes.
 * Uma assinatura constante entre hashes distintos e que denunciaria um
 * assinador morto.
 */
void test_assinatura_segue_hash_e_nao_o_acaso(void) {
    char a[256], b[256], c[256];
    uint8_t der[128];
    TEST_ASSERT_EQUAL_INT(0, assinador_assinar_hash(HASH, a, sizeof a));
    TEST_ASSERT_EQUAL_INT(0, assinador_assinar_hash(HASH, b, sizeof b));
    TEST_ASSERT_EQUAL_INT(0, assinador_assinar_hash(OUTRO_HASH, c, sizeof c));

    TEST_ASSERT_EQUAL_STRING(a, b);                     /* RFC 6979 */
    TEST_ASSERT_TRUE(strcmp(a, c) != 0);                /* segue o hash */

    /* Ambas continuam DER valido, nao so strings diferentes. */
    size_t na = base64_decode(a, der, sizeof der);
    TEST_ASSERT_EQUAL_HEX8(0x30, der[0]);
    TEST_ASSERT_EQUAL_UINT(na - 2, der[1]);
    size_t nc = base64_decode(c, der, sizeof der);
    TEST_ASSERT_EQUAL_HEX8(0x30, der[0]);
    TEST_ASSERT_EQUAL_UINT(nc - 2, der[1]);
}

void test_chave_sobrevive_a_reinicio_do_modulo(void) {
    char fp1[100], fp2[100];
    assinador_fingerprint(fp1);
    TEST_ASSERT_EQUAL_INT(0, assinador_iniciar());   /* recarrega do NVS */
    assinador_fingerprint(fp2);
    TEST_ASSERT_EQUAL_STRING(fp1, fp2);
}

/* Despeja PEM e assinatura na serie para a verificacao cruzada com o Python
 * (contrato/identidade.py no odoo_sentinela). Nao e um teste: e a unica forma
 * de tirar da placa os bytes que o servidor tem mesmo de aceitar. */
void test_despeja_para_verificacao_cruzada(void) {
    char pem[512], sig[256], fp[100];
    TEST_ASSERT_EQUAL_INT(0, assinador_pubkey_pem(pem, sizeof pem));
    TEST_ASSERT_EQUAL_INT(0, assinador_assinar_hash(HASH, sig, sizeof sig));
    TEST_ASSERT_EQUAL_INT(0, assinador_fingerprint(fp));
    printf("\n===XCHECK-INICIO===\nHASH=%s\nSIG=%s\nFP=%s\nPEM=\n%s===XCHECK-FIM===\n",
           HASH, sig, fp, pem);
}

void app_main(void) {
    /* Esperar que o leitor de testes do PlatformIO abra a porta.
     *
     * No USB Serial/JTAG nativo nao ha UART: o CDC so existe enquanto o host o
     * tem aberto, e o que o firmware escreve antes disso cabe num buffer
     * pequeno e depois e DESCARTADO (armadilha 13). Entre o esptool reiniciar
     * a placa e o `pio test` abrir a porta passam alguns segundos — sem esta
     * espera o Unity ja acabou quando alguem esta a ouvir, e o teste fica
     * pendurado 600 s a espera de uma saida que ja foi para o lixo. */
    vTaskDelay(pdMS_TO_TICKS(12000));

    nvs_flash_init();
    UNITY_BEGIN();
    RUN_TEST(test_inicia_e_gera_chave);
    RUN_TEST(test_pubkey_sai_em_pem);
    RUN_TEST(test_fingerprint_tem_formato_de_octetos);
    RUN_TEST(test_assinatura_decodifica_para_der_de_ecdsa);
    RUN_TEST(test_assinatura_segue_hash_e_nao_o_acaso);
    RUN_TEST(test_chave_sobrevive_a_reinicio_do_modulo);
    RUN_TEST(test_despeja_para_verificacao_cruzada);
    UNITY_END();
}
