#include <string.h>
#include <unity.h>
#include "contrato/formato.h"
#include "contrato/fmt_num.h"

void setUp(void) {}
void tearDown(void) {}

static const char *SEED =
    "5cb25d3c4cd967bb566bce1a9d3ca5bb50ab0949048dbade5443ebf13edc29a9";

void test_fmt_valor_apara_zeros_mantendo_uma_casa(void) {
    char b[32];
    fmt_valor(19.8, b, sizeof b);   TEST_ASSERT_EQUAL_STRING("19.8", b);
    fmt_valor(20.05, b, sizeof b);  TEST_ASSERT_EQUAL_STRING("20.05", b);
    fmt_valor(18.0, b, sizeof b);   TEST_ASSERT_EQUAL_STRING("18.0", b);
    fmt_valor(-3.1, b, sizeof b);   TEST_ASSERT_EQUAL_STRING("-3.1", b);
}

void test_fmt_coef_sempre_quatro_casas(void) {
    char b[32];
    fmt_coef(0.965, b, sizeof b);   TEST_ASSERT_EQUAL_STRING("0.9650", b);
    fmt_coef(-0.12, b, sizeof b);   TEST_ASSERT_EQUAL_STRING("-0.1200", b);
}

void test_primeira_linha_bate_com_o_python(void) {
    char linha[512], hash[65];
    int n = formato_linha_leitura(linha, sizeof linha, SEED, 1,
        "2026-07-27T08:00:00-03:00", "SNR-EXP-TEMP-01", "AREA-EXPURGO",
        "temperatura", 19.8, "C", "4-20ma", "ok", 3, 0.9650, -0.1200, hash);
    TEST_ASSERT_GREATER_THAN_INT(0, n);
    TEST_ASSERT_EQUAL_STRING(
        "1|2026-07-27T08:00:00-03:00|SNR-EXP-TEMP-01|AREA-EXPURGO|temperatura|"
        "19.8|C|4-20ma|ok|3|0.9650|-0.1200|"
        "930cad814821e898ba99b106b3d9acea126d433180f60336b665a48b6fcec987", linha);
    TEST_ASSERT_EQUAL_STRING(
        "930cad814821e898ba99b106b3d9acea126d433180f60336b665a48b6fcec987", hash);
}

void test_segunda_linha_encadeia_no_hash_da_primeira(void) {
    char linha[512], hash[65];
    formato_linha_leitura(linha, sizeof linha,
        "930cad814821e898ba99b106b3d9acea126d433180f60336b665a48b6fcec987", 2,
        "2026-07-27T08:01:00-03:00", "SNR-EXP-TEMP-01", "AREA-EXPURGO",
        "temperatura", 20.05, "C", "4-20ma", "ok", 3, 0.9650, -0.1200, hash);
    TEST_ASSERT_EQUAL_STRING(
        "3278eac82426e28f682f00ac1f009da14565ae2351bf39a54c641dd1f0014cef", hash);
}

/* Deviation 3: fmt_valor e a rotina mais arriscada da task — substituto
 * artesanal do str(float) do Python. Estes casos cobrem o que o plano nao
 * cobria: inteiros grandes, negativos, quatro casas significativas que nao
 * podem ser aparadas, e arredondamento de %.4f onde C e Python podem divergir
 * (ver relatorio da task para o raciocinio de cada um). */
void test_fmt_valor_inteiro_grande_mantem_uma_casa(void) {
    char b[32];
    fmt_valor(100.0, b, sizeof b);  TEST_ASSERT_EQUAL_STRING("100.0", b);
    fmt_valor(0.0, b, sizeof b);    TEST_ASSERT_EQUAL_STRING("0.0", b);
}

void test_fmt_valor_negativo_apara_para_uma_casa(void) {
    char b[32];
    fmt_valor(-18.0, b, sizeof b);  TEST_ASSERT_EQUAL_STRING("-18.0", b);
}

void test_fmt_valor_quatro_casas_significativas_nao_apara(void) {
    char b[32];
    fmt_valor(1.2345, b, sizeof b); TEST_ASSERT_EQUAL_STRING("1.2345", b);
}

/* %.4f arredonda 0.00005 para "0.0001" (o double de 0.00005 e ligeiramente
 * maior que o decimal exato, medido com printf("%.20f", ...)), 2.00004 para
 * "2.0000" -> aparado "2.0", e 1.9999 fica exato. Python str() mostraria
 * "5e-05", "2.00004" e "1.9999" — o FORMATO diverge nos tres (notacao
 * cientifica vs. decimal fixo, quatro casas vs. cinco), mesmo quando o valor
 * numerico bate. Documentado no relatorio; nao e para corrigir aqui, o hash e
 * sobre o texto que o C escreveu. */
void test_fmt_valor_arredondamento_quatro_casas_diverge_do_python(void) {
    char b[32];
    fmt_valor(0.00005, b, sizeof b); TEST_ASSERT_EQUAL_STRING("0.0001", b);
    fmt_valor(2.00004, b, sizeof b); TEST_ASSERT_EQUAL_STRING("2.0", b);
    fmt_valor(1.9999, b, sizeof b);  TEST_ASSERT_EQUAL_STRING("1.9999", b);
}

/* Buffer curto demais para o valor: snprintf trunca e sempre termina em NUL
 * dentro do espaco dado (contrato do proprio snprintf), entao nao ha overflow
 * — so uma string incompleta ("19." em vez de "19.8" com max=4). */
void test_fmt_valor_buffer_curto_trunca_sem_overflow(void) {
    char b[4] = {'X', 'X', 'X', 'X'};
    fmt_valor(19.8, b, sizeof b);
    TEST_ASSERT_EQUAL_STRING("19.", b);
}

/* Nenhum teste acima passa sensor_id/area_id invalido por formato_linha_leitura
 * — uma mutacao que desliga a checagem de formato_identificador_valido aqui
 * passa despercebida sem isto (achado por mutation testing na Task 2). */
void test_linha_leitura_rejeita_sensor_id_com_pipe(void) {
    char linha[512], hash[65];
    int n = formato_linha_leitura(linha, sizeof linha, SEED, 1,
        "2026-07-27T08:00:00-03:00", "SNR|MAU", "AREA-EXPURGO",
        "temperatura", 19.8, "C", "4-20ma", "ok", 3, 0.9650, -0.1200, hash);
    TEST_ASSERT_EQUAL_INT(-1, n);
}

void test_linha_leitura_rejeita_area_id_com_pipe(void) {
    char linha[512], hash[65];
    int n = formato_linha_leitura(linha, sizeof linha, SEED, 1,
        "2026-07-27T08:00:00-03:00", "SNR-EXP-TEMP-01", "AREA|MAU",
        "temperatura", 19.8, "C", "4-20ma", "ok", 3, 0.9650, -0.1200, hash);
    TEST_ASSERT_EQUAL_INT(-1, n);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_fmt_valor_apara_zeros_mantendo_uma_casa);
    RUN_TEST(test_fmt_coef_sempre_quatro_casas);
    RUN_TEST(test_primeira_linha_bate_com_o_python);
    RUN_TEST(test_segunda_linha_encadeia_no_hash_da_primeira);
    RUN_TEST(test_fmt_valor_inteiro_grande_mantem_uma_casa);
    RUN_TEST(test_fmt_valor_negativo_apara_para_uma_casa);
    RUN_TEST(test_fmt_valor_quatro_casas_significativas_nao_apara);
    RUN_TEST(test_fmt_valor_arredondamento_quatro_casas_diverge_do_python);
    RUN_TEST(test_fmt_valor_buffer_curto_trunca_sem_overflow);
    RUN_TEST(test_linha_leitura_rejeita_sensor_id_com_pipe);
    RUN_TEST(test_linha_leitura_rejeita_area_id_com_pipe);
    return UNITY_END();
}
