#include <string.h>
#include <unity.h>
#include "contrato/formato.h"
#include "crypto/sha256.h"
#include "crypto/base64.h"

void setUp(void) {}
void tearDown(void) {}

static const char *CABECALHO_ESPERADO =
    "# schema_version: 3\n"
    "# tipo_arquivo: leituras\n"
    "# cliente_id: CLI-000123\n"
    "# site_id: SITE-0001\n"
    "# coletor_id: COL-TEST-01\n"
    "# hub_id: HUB-TEST-01\n"
    "# coletor_pubkey_fingerprint: 9F:3A:7E:B1\n"
    "# data_referencia: 2026-07-27\n"
    "# timezone_offset: -03:00\n"
    "# firmware_version: 0.1.0\n"
    "# colunas: seq|timestamp|sensor_id|area_id|tipo_medida|valor|unidade|"
    "protocolo_origem|status_leitura|cert_ver|cal_ganho|cal_offset|hash|sig\n"
    "# dia_anterior_hash_final: N/A\n";

void test_cabecalho_leituras_bate_com_o_python(void) {
    char buf[1024];
    int n = formato_montar_cabecalho(buf, sizeof buf, "leituras", "COL-TEST-01",
                                     "HUB-TEST-01", "9F:3A:7E:B1", "2026-07-27",
                                     "-03:00", "0.1.0", "CLI-000123", "SITE-0001");
    TEST_ASSERT_GREATER_THAN_INT(0, n);
    TEST_ASSERT_EQUAL_STRING(CABECALHO_ESPERADO, buf);
}

void test_seed_da_cadeia_bate_com_o_python(void) {
    char hash[65];
    formato_hash_seed(CABECALHO_ESPERADO, hash);
    TEST_ASSERT_EQUAL_STRING(
        "5cb25d3c4cd967bb566bce1a9d3ca5bb50ab0949048dbade5443ebf13edc29a9", hash);
}

void test_cabecalho_alarmes_nao_tem_dia_anterior(void) {
    char buf[1024];
    formato_montar_cabecalho(buf, sizeof buf, "alarmes", "COL-TEST-01", "HUB-TEST-01",
                             "9F:3A:7E:B1", "2026-07-27", "-03:00", "0.1.0",
                             "CLI-000123", "SITE-0001");
    TEST_ASSERT_NULL(strstr(buf, "dia_anterior_hash_final"));
    TEST_ASSERT_NOT_NULL(strstr(buf, "# tipo_arquivo: alarmes\n"));
    TEST_ASSERT_NOT_NULL(strstr(buf, "|tipo_evento|tipo_violacao|"));
}

void test_identificador_com_pipe_e_rejeitado(void) {
    char buf[1024];
    int n = formato_montar_cabecalho(buf, sizeof buf, "leituras", "COL|MAU",
                                     "HUB-TEST-01", "9F:3A:7E:B1", "2026-07-27",
                                     "-03:00", "0.1.0", "CLI-000123", "SITE-0001");
    TEST_ASSERT_EQUAL_INT(-1, n);
}

/* Vetores classicos do RFC 4648 (secao 10): cobrem os tres restos possiveis do
 * ultimo grupo de 3 bytes (0, 1, 2 bytes sobrando -> 0, 2 ou 1 '=' de padding). */
void test_base64_encode_vetores_conhecidos(void) {
    char buf[16];

    TEST_ASSERT_EQUAL_UINT(4, base64_encode((const uint8_t *)"Man", 3, buf, sizeof buf));
    TEST_ASSERT_EQUAL_STRING("TWFu", buf);

    TEST_ASSERT_EQUAL_UINT(4, base64_encode((const uint8_t *)"Ma", 2, buf, sizeof buf));
    TEST_ASSERT_EQUAL_STRING("TWE=", buf);

    TEST_ASSERT_EQUAL_UINT(4, base64_encode((const uint8_t *)"M", 1, buf, sizeof buf));
    TEST_ASSERT_EQUAL_STRING("TQ==", buf);
}

void test_base64_decode_vetores_conhecidos(void) {
    uint8_t buf[16];
    size_t n;

    n = base64_decode("TWFu", buf, sizeof buf);
    TEST_ASSERT_EQUAL_UINT(3, n);
    TEST_ASSERT_EQUAL_MEMORY("Man", buf, 3);

    n = base64_decode("TWE=", buf, sizeof buf);
    TEST_ASSERT_EQUAL_UINT(2, n);
    TEST_ASSERT_EQUAL_MEMORY("Ma", buf, 2);

    n = base64_decode("TQ==", buf, sizeof buf);
    TEST_ASSERT_EQUAL_UINT(1, n);
    TEST_ASSERT_EQUAL_MEMORY("M", buf, 1);
}

void test_base64_round_trip(void) {
    const uint8_t original[] = {0x00, 0x01, 0x02, 0xFF, 0xAB, 0x7E, 0x10, 0x9D};
    char codificado[32];
    uint8_t decodificado[32];

    size_t n_codificado = base64_encode(original, sizeof original, codificado, sizeof codificado);
    TEST_ASSERT_GREATER_THAN_UINT(0, n_codificado);

    size_t n_decodificado = base64_decode(codificado, decodificado, sizeof decodificado);
    TEST_ASSERT_EQUAL_UINT(sizeof original, n_decodificado);
    TEST_ASSERT_EQUAL_MEMORY(original, decodificado, sizeof original);
}

/* Tamanho que nao e multiplo de 4 e caractere fora do alfabeto sao os dois
 * jeitos mais faceis de uma assinatura corrompida chegar aqui (Task 7). */
void test_base64_decode_entrada_invalida(void) {
    uint8_t buf[16];

    TEST_ASSERT_EQUAL_UINT(0, base64_decode("TWF", buf, sizeof buf));
    TEST_ASSERT_EQUAL_UINT(0, base64_decode("TW!u", buf, sizeof buf));
    TEST_ASSERT_EQUAL_UINT(0, base64_decode("", buf, sizeof buf));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_cabecalho_leituras_bate_com_o_python);
    RUN_TEST(test_seed_da_cadeia_bate_com_o_python);
    RUN_TEST(test_cabecalho_alarmes_nao_tem_dia_anterior);
    RUN_TEST(test_identificador_com_pipe_e_rejeitado);
    RUN_TEST(test_base64_encode_vetores_conhecidos);
    RUN_TEST(test_base64_decode_vetores_conhecidos);
    RUN_TEST(test_base64_round_trip);
    RUN_TEST(test_base64_decode_entrada_invalida);
    return UNITY_END();
}
