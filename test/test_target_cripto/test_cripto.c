/* Testes do assinador ECDSA. Correm NO ALVO (env:coletor) porque dependem de
 * mbedTLS e do NVS, que nao existem no env:native.
 *
 * NUNCA chamar nvs_flash_erase() aqui: apagaria a chave privada do coletor (que
 * nao se recupera), as credenciais de WiFi e o PIN da tela de configuracao.
 *
 * E NUNCA chamar nvs_flash_init() aqui: e o assinador que tem de o fazer, e um
 * nvs_flash_init no app_main mascara essa falta — a suite passava toda com o
 * modulo a depender de outra pessoa arrancar o NVS por ele. */
#include <stdio.h>
#include <string.h>
#include <unity.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include "mbedtls/pk.h"
#include "mbedtls/sha256.h"
#include "crypto/assinador.h"
#include "crypto/base64.h"

void setUp(void) {}
void tearDown(void) {}

static const char *HASH =
    "5cb25d3c4cd967bb566bce1a9d3ca5bb50ab0949048dbade5443ebf13edc29a9";
static const char *OUTRO_HASH =
    "0000000000000000000000000000000000000000000000000000000000000000";

/* DER SubjectPublicKeyInfo de uma P-256 da 91 bytes. */
#define DER_PUB_TESTE 160

/* Corre PRIMEIRO, de proposito: e a unica janela em que o modulo ainda nao foi
 * iniciado, e portanto a unica em que o ramo "sem chave" e alcancavel. */
void test_recusa_tudo_antes_de_iniciar(void) {
    char b[ASSINADOR_PEM_MAX];
    TEST_ASSERT_EQUAL_INT(-1, assinador_fingerprint(b));
    TEST_ASSERT_EQUAL_INT(-1, assinador_pubkey_pem(b, sizeof b));
    TEST_ASSERT_EQUAL_INT(-1, assinador_assinar_hash(HASH, b, sizeof b));
}

void test_inicia_e_gera_chave(void) {
    TEST_ASSERT_EQUAL_INT(0, assinador_iniciar());
}

void test_pubkey_sai_em_pem(void) {
    char pem[ASSINADOR_PEM_MAX];
    TEST_ASSERT_EQUAL_INT(0, assinador_pubkey_pem(pem, sizeof pem));
    TEST_ASSERT_NOT_NULL(strstr(pem, "-----BEGIN PUBLIC KEY-----"));
    TEST_ASSERT_NOT_NULL(strstr(pem, "-----END PUBLIC KEY-----"));
}

void test_fingerprint_tem_formato_de_octetos(void) {
    char fp[ASSINADOR_FP_MAX];
    TEST_ASSERT_EQUAL_INT(0, assinador_fingerprint(fp));
    TEST_ASSERT_EQUAL_UINT(95, strlen(fp));   /* 32 octetos hex + 31 ':' */
    TEST_ASSERT_EQUAL_CHAR(':', fp[2]);
}

void test_assinatura_decodifica_para_der_de_ecdsa(void) {
    char sig[ASSINADOR_SIG_B64_MAX];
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
 * O UNICO teste de alvo que ve o CONTEUDO da assinatura, e nao so a forma.
 *
 * Tudo o resto aqui passa com a assinatura feita sobre os bytes errados — foi
 * medido: assinando os 32 bytes crus em vez dos 64 caracteres ASCII, os outros
 * testes ficam todos verdes e so o Python do servidor recusa. Este fecha esse
 * buraco no proprio aparelho, re-derivando o digest AQUI em vez de o pedir ao
 * modulo, e verificando com a publica extraida do PEM que o modulo exporta.
 *
 * NAO substitui a verificacao cruzada com o contrato/identidade.py: um
 * mal-entendido partilhado sobre a codificacao DER sobrevive a este teste e
 * morre na do Python. Ver docs/BUILD.md.
 */
void test_assinatura_verifica_contra_a_publica_exportada(void) {
    char pem[ASSINADOR_PEM_MAX], sig[ASSINADOR_SIG_B64_MAX];
    uint8_t der[128];
    TEST_ASSERT_EQUAL_INT(0, assinador_pubkey_pem(pem, sizeof pem));
    TEST_ASSERT_EQUAL_INT(0, assinador_assinar_hash(HASH, sig, sizeof sig));
    size_t n = base64_decode(sig, der, sizeof der);
    TEST_ASSERT_GREATER_THAN_UINT(0, n);

    /* Nota: se algum TEST_ASSERT daqui para baixo disparar, o Unity faz longjmp
     * e o mbedtls_pk_free(&pub) la no fim nao corre. Fuga de heap so no caminho
     * de FALHA, dentro do binario de teste — nao vale reestruturar o teste
     * inteiro (setUp/tearDown com estado global) para a evitar. */
    mbedtls_pk_context pub;
    mbedtls_pk_init(&pub);
    /* strlen+1: o parser de PEM exige o terminador nulo dentro do comprimento. */
    TEST_ASSERT_EQUAL_INT(0, mbedtls_pk_parse_public_key(
                                 &pub, (const unsigned char *)pem, strlen(pem) + 1));

    uint8_t digest[32];
    TEST_ASSERT_EQUAL_INT(
        0, mbedtls_sha256((const unsigned char *)HASH, 64, digest, 0));
    TEST_ASSERT_EQUAL_INT(0, mbedtls_pk_verify(&pub, MBEDTLS_MD_SHA256, digest,
                                               sizeof digest, der, n));

    /* Pelo mesmo caminho independente, o VALOR do fingerprint e nao so o
     * formato: SHA-256 do DER da publica que acabamos de reconstruir. */
    uint8_t pub_der[DER_PUB_TESTE];
    int m = mbedtls_pk_write_pubkey_der(&pub, pub_der, sizeof pub_der);
    TEST_ASSERT_GREATER_THAN_INT(0, m);
    TEST_ASSERT_EQUAL_INT(
        0, mbedtls_sha256(pub_der + sizeof pub_der - m, (size_t)m, digest, 0));

    char esperado[ASSINADOR_FP_MAX], obtido[ASSINADOR_FP_MAX];
    for (int i = 0; i < 32; i++)
        snprintf(esperado + i * 3, 4, i < 31 ? "%02X:" : "%02X", digest[i]);
    TEST_ASSERT_EQUAL_INT(0, assinador_fingerprint(obtido));
    TEST_ASSERT_EQUAL_STRING(esperado, obtido);

    mbedtls_pk_free(&pub);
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
    char a[ASSINADOR_SIG_B64_MAX], b[ASSINADOR_SIG_B64_MAX], c[ASSINADOR_SIG_B64_MAX];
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

/* Entradas invalidas e buffers curtos. O contrato do cabecalho diz que nada
 * TRUNCA — e isso que a parte do buffer curto pina. */
void test_recusa_entrada_invalida_sem_truncar(void) {
    char sig[ASSINADOR_SIG_B64_MAX];
    TEST_ASSERT_EQUAL_INT(-1, assinador_assinar_hash(NULL, sig, sizeof sig));
    TEST_ASSERT_EQUAL_INT(-1, assinador_assinar_hash("curto demais", sig, sizeof sig));
    TEST_ASSERT_EQUAL_INT(-1, assinador_assinar_hash(HASH, NULL, sizeof sig));

    sig[0] = 'x';
    TEST_ASSERT_EQUAL_INT(-1, assinador_assinar_hash(HASH, sig, 10));
    TEST_ASSERT_EQUAL_CHAR('\0', sig[0]);   /* vazio, nunca meia assinatura */

    char pem[40];
    pem[0] = 'x';
    TEST_ASSERT_EQUAL_INT(-1, assinador_pubkey_pem(pem, sizeof pem));
    TEST_ASSERT_EQUAL_CHAR('x', pem[0]);    /* intocado */
}

/*
 * O marcador "ec_gen" tem de EXISTIR depois de um arranque com chave.
 *
 * Sem isto a proteccao contra sobrescrever uma chave corrompida era inerte em
 * toda a placa que ja tinha chave: o marcador so era escrito por
 * gerar_e_gravar, que nunca mais corre depois do primeiro boot. A suite passava
 * 10/10 com a proteccao desligada — este teste e o que a torna visivel.
 */
void test_marcador_de_identidade_existe(void) {
    nvs_handle_t h;
    TEST_ASSERT_EQUAL_INT(ESP_OK, nvs_open("coletor", NVS_READONLY, &h));
    uint8_t marca = 0;
    esp_err_t e = nvs_get_u8(h, "ec_gen", &marca);
    nvs_close(h);
    TEST_ASSERT_EQUAL_INT(ESP_OK, e);
    TEST_ASSERT_EQUAL_UINT8(1, marca);
}

void test_chave_sobrevive_a_reinicio_do_modulo(void) {
    char fp1[ASSINADOR_FP_MAX], fp2[ASSINADOR_FP_MAX];
    TEST_ASSERT_EQUAL_INT(0, assinador_fingerprint(fp1));
    TEST_ASSERT_EQUAL_INT(0, assinador_iniciar());   /* recarrega do NVS */
    TEST_ASSERT_EQUAL_INT(0, assinador_fingerprint(fp2));
    TEST_ASSERT_EQUAL_STRING(fp1, fp2);
}

/* Despeja PEM e assinatura na serie para a verificacao cruzada com o Python
 * (contrato/identidade.py no odoo_sentinela). Nao e um teste: e a unica forma
 * de tirar da placa os bytes que o servidor tem mesmo de aceitar. Receita em
 * docs/BUILD.md. */
void test_despeja_para_verificacao_cruzada(void) {
    char pem[ASSINADOR_PEM_MAX], sig[ASSINADOR_SIG_B64_MAX], fp[ASSINADOR_FP_MAX];
    TEST_ASSERT_EQUAL_INT(0, assinador_pubkey_pem(pem, sizeof pem));
    TEST_ASSERT_EQUAL_INT(0, assinador_assinar_hash(HASH, sig, sizeof sig));
    TEST_ASSERT_EQUAL_INT(0, assinador_fingerprint(fp));
    /* A marca de agua sai aqui porque e o numero que a T8 precisa para
     * dimensionar a pilha da tarefa de coleta, e a contagem estatica de frames
     * no ELF apanha arestas de chamada falsas (inflaciona). Isto e medido. */
    printf("\n===XCHECK-INICIO===\nHASH=%s\nSIG=%s\nFP=%s\nPILHA_LIVRE=%u\nPEM=\n%s"
           "===XCHECK-FIM===\n",
           HASH, sig, fp, (unsigned)uxTaskGetStackHighWaterMark(NULL), pem);
}

void app_main(void) {
    /* Esperar que o leitor de testes do PlatformIO abra a porta.
     *
     * No USB Serial/JTAG nativo nao ha UART: o CDC so existe enquanto o host o
     * tem aberto, e o que o firmware escreve antes disso cabe num buffer
     * pequeno e depois e DESCARTADO (armadilha 13). Entre o esptool reiniciar
     * a placa e o `pio test` abrir a porta passam alguns segundos — sem esta
     * espera o Unity ja acabou quando alguem esta a ouvir, e o teste fica
     * pendurado 600 s a espera de uma saida que ja foi para o lixo.
     *
     * PORQUE E UM VALOR FIXO E NAO UMA SONDA: `usb_serial_jtag_is_connected()`
     * parece a resposta e nao e. Comeca em `true` ("always assume connected
     * until we are sure it is not", usb_serial_jtag_connection_monitor.c:42) e
     * o que segue depois sao os pacotes SOF do USB — ou seja, se ha um HOST
     * enumerado do outro lado do cabo, o que e verdade durante toda a sessao.
     * Nao diz o que precisamos: se alguma APLICACAO abriu o CDC e o esta a
     * esvaziar. Foi tentado e o resultado foi o sintoma exacto que esta espera
     * existe para evitar — a sonda passou de imediato, a suite correu para um
     * buffer que ninguem leu, e o `pio test` ficou pendurado.
     *
     * Se um dia isto nao chegar, o sintoma e uma espera longa sem saida
     * nenhuma; subir o valor e o primeiro remedio. */
    vTaskDelay(pdMS_TO_TICKS(12000));

    /* Antes do UNITY_BEGIN: quem se ligar tarde ve isto e sabe que a suite ja
     * arrancou, em vez de olhar para uma serial muda durante 600 s. */
    printf("\n[test_target_cripto] a comecar\n");

    UNITY_BEGIN();
    RUN_TEST(test_recusa_tudo_antes_de_iniciar);
    RUN_TEST(test_inicia_e_gera_chave);
    RUN_TEST(test_pubkey_sai_em_pem);
    RUN_TEST(test_fingerprint_tem_formato_de_octetos);
    RUN_TEST(test_assinatura_decodifica_para_der_de_ecdsa);
    RUN_TEST(test_assinatura_verifica_contra_a_publica_exportada);
    RUN_TEST(test_assinatura_segue_hash_e_nao_o_acaso);
    RUN_TEST(test_recusa_entrada_invalida_sem_truncar);
    RUN_TEST(test_marcador_de_identidade_existe);
    RUN_TEST(test_chave_sobrevive_a_reinicio_do_modulo);
    RUN_TEST(test_despeja_para_verificacao_cruzada);
    UNITY_END();
}
