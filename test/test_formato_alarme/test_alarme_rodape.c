#include <string.h>
#include <unity.h>
#include "contrato/formato.h"

void setUp(void) {}
void tearDown(void) {}

static const char *SEED =
    "1c80899d97b0c5874c4aea103740b464567bec0672d8813cb4bb85277c4a2ead";

void test_cabecalho_de_alarmes_semeia_a_cadeia(void) {
    char cab[1024], hash[65];
    formato_montar_cabecalho(cab, sizeof cab, "alarmes", "COL-TEST-01", "HUB-TEST-01",
                             "9F:3A:7E:B1", "2026-07-27", "-03:00", "0.1.0",
                             "CLI-000123", "SITE-0001", 1, 1, NULL, "normal");
    formato_hash_seed(cab, hash);
    TEST_ASSERT_EQUAL_STRING(
        "1c80899d97b0c5874c4aea103740b464567bec0672d8813cb4bb85277c4a2ead", hash);
}

void test_linha_de_alarme_bate_com_o_python(void) {
    char linha[512], hash[65];
    formato_linha_alarme(linha, sizeof linha, SEED, 1,
        "2026-07-27T08:05:00-03:00", "SNR-EXP-TEMP-01", "AREA-EXPURGO", "temperatura",
        "entrada_alarme", "acima_limite", 23.4, 1, 18.0, 1, 22.0, hash);
    TEST_ASSERT_EQUAL_STRING(
        "1|2026-07-27T08:05:00-03:00|SNR-EXP-TEMP-01|AREA-EXPURGO|temperatura|"
        "entrada_alarme|acima_limite|23.4|18.0|22.0|"
        "d56a55708610222dd0b5c8f1ca6d4ff7bbd9012f3db294a12d71625c825ee4b8", linha);
    TEST_ASSERT_EQUAL_STRING(
        "d56a55708610222dd0b5c8f1ca6d4ff7bbd9012f3db294a12d71625c825ee4b8", hash);
}

/* Deviation 5: pinada byte a byte, nao so um strstr do travessao — a mesma
 * licao do COLUNAS_ALARMES da Task 1. Literal gerado correndo o
 * contrato/formato.py real (gerar_linha_alarme("00", 1, ..., 1.8, 2.5, None)).
 * O strstr do em-dash fica so como marcador de intencao. */
void test_limite_ausente_vira_travessao(void) {
    char linha[512], hash[65];
    formato_linha_alarme(linha, sizeof linha, "00", 1, "2026-07-27T08:05:00-03:00",
        "S1", "A1", "temperatura", "entrada_alarme", "abaixo_limite",
        1.8, 1, 2.5, 0, 0.0, hash);
    TEST_ASSERT_EQUAL_STRING(
        "1|2026-07-27T08:05:00-03:00|S1|A1|temperatura|entrada_alarme|abaixo_limite|"
        "1.8|2.5|\xE2\x80\x94|"
        "ff60cd3d338a031d31cc475be869a919092697d444570b5162b0fdafcfb6d34b", linha);
    TEST_ASSERT_NOT_NULL(strstr(linha, "|2.5|\xE2\x80\x94|"));
}

/* Follow-up de revisao (item 7): o par natural de test_limite_ausente_vira_travessao
 * em falta — la e o MIN que falta, aqui e o MAX. Fixture gerada correndo
 * gerar_linha_alarme("00", 1, "2026-07-27T08:05:00-03:00", "S1", "A1",
 * "temperatura", "entrada_alarme", "acima_limite", 23.0, None, 22.0). */
void test_limite_min_ausente_max_presente(void) {
    char linha[512], hash[65];
    formato_linha_alarme(linha, sizeof linha, "00", 1, "2026-07-27T08:05:00-03:00",
        "S1", "A1", "temperatura", "entrada_alarme", "acima_limite",
        23.0, 0, 0.0, 1, 22.0, hash);
    TEST_ASSERT_EQUAL_STRING(
        "1|2026-07-27T08:05:00-03:00|S1|A1|temperatura|entrada_alarme|acima_limite|"
        "23.0|\xE2\x80\x94|22.0|"
        "cb65652534f856171b83897290f91c3d55f0d6fc2bae8f5dc8be27510a5a1c13", linha);
}

/* Deviation 6: os dois limites ausentes ao mesmo tempo — o plano so testava
 * um. Fixture gerada correndo gerar_linha_alarme("00", 1, ..., 5.0, None, None). */
void test_ambos_limites_ausentes(void) {
    char linha[512], hash[65];
    formato_linha_alarme(linha, sizeof linha, "00", 1, "2026-07-27T08:05:00-03:00",
        "S1", "A1", "temperatura", "entrada_alarme", "fora_de_faixa",
        5.0, 0, 0.0, 0, 0.0, hash);
    TEST_ASSERT_EQUAL_STRING(
        "1|2026-07-27T08:05:00-03:00|S1|A1|temperatura|entrada_alarme|fora_de_faixa|"
        "5.0|\xE2\x80\x94|\xE2\x80\x94|"
        "9276f594f65ddf1814b127d968956873607b67db2a8bf2304e0ca1ed80717f02", linha);
}

/* Deviation 6: par encadeado — a segunda linha usa o hash da primeira como
 * hash_anterior. Fixture gerada correndo gerar_linha_alarme(hash1, 2, ...). */
void test_segunda_linha_de_alarme_encadeia_no_hash_da_primeira(void) {
    char linha[512], hash[65];
    formato_linha_alarme(linha, sizeof linha,
        "d56a55708610222dd0b5c8f1ca6d4ff7bbd9012f3db294a12d71625c825ee4b8", 2,
        "2026-07-27T08:06:00-03:00", "SNR-EXP-TEMP-01", "AREA-EXPURGO", "temperatura",
        "saida_alarme", "acima_limite", 19.9, 1, 18.0, 1, 22.0, hash);
    TEST_ASSERT_EQUAL_STRING(
        "2|2026-07-27T08:06:00-03:00|SNR-EXP-TEMP-01|AREA-EXPURGO|temperatura|"
        "saida_alarme|acima_limite|19.9|18.0|22.0|"
        "37f68138e19c8e37cb2bc1b18c5183bbbb1e0d886181807a7cef2e2090105775", linha);
    TEST_ASSERT_EQUAL_STRING(
        "37f68138e19c8e37cb2bc1b18c5183bbbb1e0d886181807a7cef2e2090105775", hash);
}

/* Deviation 6: sensor_id/area_id invalidos tem de devolver -1 SEM tocar em
 * `saida`/`novo_hash` — a mesma mutacao (apagar o guard) deixou a suite
 * inteira verde na Task 2. */
void test_linha_alarme_rejeita_sensor_id_com_pipe(void) {
    char linha[512], hash[65];
    memset(linha, 'X', sizeof linha);
    memset(hash, 'X', sizeof hash);
    int n = formato_linha_alarme(linha, sizeof linha, SEED, 1,
        "2026-07-27T08:05:00-03:00", "SNR|MAU", "AREA-EXPURGO", "temperatura",
        "entrada_alarme", "acima_limite", 23.4, 1, 18.0, 1, 22.0, hash);
    TEST_ASSERT_EQUAL_INT(-1, n);
    TEST_ASSERT_EQUAL_CHAR('X', linha[0]);
    TEST_ASSERT_EQUAL_CHAR('X', hash[0]);
}

void test_linha_alarme_rejeita_area_id_com_pipe(void) {
    char linha[512], hash[65];
    memset(linha, 'X', sizeof linha);
    memset(hash, 'X', sizeof hash);
    int n = formato_linha_alarme(linha, sizeof linha, SEED, 1,
        "2026-07-27T08:05:00-03:00", "SNR-EXP-TEMP-01", "AREA|MAU", "temperatura",
        "entrada_alarme", "acima_limite", 23.4, 1, 18.0, 1, 22.0, hash);
    TEST_ASSERT_EQUAL_INT(-1, n);
    TEST_ASSERT_EQUAL_CHAR('X', linha[0]);
    TEST_ASSERT_EQUAL_CHAR('X', hash[0]);
}

/* Deviation 3: a fronteira exacta do `+ 66`, a mesma constante e o mesmo
 * risco de mutante (+65 trunca um hex e mente sobre o comprimento; +67
 * aceita um buffer curto demais e o snprintf final trunca em silencio).
 * sem_hash da fixture "bate com o python" tem 111 bytes; 111 + '|' + 64 hex
 * + NUL = 177. */
void test_linha_alarme_fronteira_exacta_do_buffer(void) {
    char justo[177], curto[176], hash[65];
    int n = formato_linha_alarme(justo, sizeof justo, SEED, 1,
        "2026-07-27T08:05:00-03:00", "SNR-EXP-TEMP-01", "AREA-EXPURGO", "temperatura",
        "entrada_alarme", "acima_limite", 23.4, 1, 18.0, 1, 22.0, hash);
    TEST_ASSERT_EQUAL_INT(176, n);
    TEST_ASSERT_EQUAL_size_t((size_t)n, strlen(justo));
    TEST_ASSERT_EQUAL_STRING(
        "d56a55708610222dd0b5c8f1ca6d4ff7bbd9012f3db294a12d71625c825ee4b8", hash);

    memset(hash, 'X', sizeof hash);
    n = formato_linha_alarme(curto, sizeof curto, SEED, 1,
        "2026-07-27T08:05:00-03:00", "SNR-EXP-TEMP-01", "AREA-EXPURGO", "temperatura",
        "entrada_alarme", "acima_limite", 23.4, 1, 18.0, 1, 22.0, hash);
    TEST_ASSERT_EQUAL_INT(-1, n);
    TEST_ASSERT_EQUAL_CHAR('X', hash[0]);
}

/* Follow-up de revisao (item 1): ate aqui os literais de rodape nao tinham
 * proveniencia — liam-se como transcricao do proprio "%s: %u\n..." de
 * formato.c em vez de conferencia cruzada. Fixture gerada correndo
 * montar_rodape(2, "3278eac8...0014cef", "ASSIN==", "total_linhas"), saida
 * conferida caracter a caracter contra a de baixo. */
void test_rodape_de_leituras(void) {
    char buf[256];
    formato_rodape(buf, sizeof buf, 2,
        "3278eac82426e28f682f00ac1f009da14565ae2351bf39a54c641dd1f0014cef",
        "ASSIN==", "total_linhas");
    TEST_ASSERT_EQUAL_STRING(
        "# total_linhas: 2\n"
        "# hash_final: 3278eac82426e28f682f00ac1f009da14565ae2351bf39a54c641dd1f0014cef\n"
        "# assinatura: ASSIN==\n", buf);
}

/* Deviation 6: campo_total = "total_eventos", o outro valor que a interface
 * nomeia e o plano nao exercita. Fixture gerada correndo
 * montar_rodape(5, "3278eac8...0014cef", "ASSIN==", "total_eventos"). */
void test_rodape_de_eventos(void) {
    char buf[256];
    formato_rodape(buf, sizeof buf, 5,
        "3278eac82426e28f682f00ac1f009da14565ae2351bf39a54c641dd1f0014cef",
        "ASSIN==", "total_eventos");
    TEST_ASSERT_EQUAL_STRING(
        "# total_eventos: 5\n"
        "# hash_final: 3278eac82426e28f682f00ac1f009da14565ae2351bf39a54c641dd1f0014cef\n"
        "# assinatura: ASSIN==\n", buf);
}

/* Deviation 6: total == 0 — um dia sem alarmes tambem sela um ficheiro.
 * Fixture gerada correndo montar_rodape(0, "3278eac8...0014cef", "ASSIN==",
 * "total_linhas"). */
void test_rodape_com_total_zero(void) {
    char buf[256];
    formato_rodape(buf, sizeof buf, 0,
        "3278eac82426e28f682f00ac1f009da14565ae2351bf39a54c641dd1f0014cef",
        "ASSIN==", "total_linhas");
    TEST_ASSERT_EQUAL_STRING(
        "# total_linhas: 0\n"
        "# hash_final: 3278eac82426e28f682f00ac1f009da14565ae2351bf39a54c641dd1f0014cef\n"
        "# assinatura: ASSIN==\n", buf);
}

/* Deviation 4: fronteira exacta do rodape. A string de
 * test_rodape_de_leituras tem 119 bytes (confirmado por strlen no teste
 * abaixo) — exact-fit (120, com o NUL) devolve o mesmo comprimento, um byte
 * a menos (119) trunca e devolve -1. */
void test_rodape_fronteira_exacta_do_buffer(void) {
    char referencia[256];
    int n_ref = formato_rodape(referencia, sizeof referencia, 2,
        "3278eac82426e28f682f00ac1f009da14565ae2351bf39a54c641dd1f0014cef",
        "ASSIN==", "total_linhas");
    TEST_ASSERT_EQUAL_INT(119, n_ref);
    TEST_ASSERT_EQUAL_size_t((size_t)n_ref, strlen(referencia));

    char justo[120];
    int n = formato_rodape(justo, sizeof justo, 2,
        "3278eac82426e28f682f00ac1f009da14565ae2351bf39a54c641dd1f0014cef",
        "ASSIN==", "total_linhas");
    TEST_ASSERT_EQUAL_INT(n_ref, n);
    TEST_ASSERT_EQUAL_STRING(referencia, justo);

    char curto[119];
    memset(curto, 'X', sizeof curto);
    n = formato_rodape(curto, sizeof curto, 2,
        "3278eac82426e28f682f00ac1f009da14565ae2351bf39a54c641dd1f0014cef",
        "ASSIN==", "total_linhas");
    TEST_ASSERT_EQUAL_INT(-1, n);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_cabecalho_de_alarmes_semeia_a_cadeia);
    RUN_TEST(test_linha_de_alarme_bate_com_o_python);
    RUN_TEST(test_limite_ausente_vira_travessao);
    RUN_TEST(test_limite_min_ausente_max_presente);
    RUN_TEST(test_ambos_limites_ausentes);
    RUN_TEST(test_segunda_linha_de_alarme_encadeia_no_hash_da_primeira);
    RUN_TEST(test_linha_alarme_rejeita_sensor_id_com_pipe);
    RUN_TEST(test_linha_alarme_rejeita_area_id_com_pipe);
    RUN_TEST(test_linha_alarme_fronteira_exacta_do_buffer);
    RUN_TEST(test_rodape_de_leituras);
    RUN_TEST(test_rodape_de_eventos);
    RUN_TEST(test_rodape_com_total_zero);
    RUN_TEST(test_rodape_fronteira_exacta_do_buffer);
    return UNITY_END();
}
