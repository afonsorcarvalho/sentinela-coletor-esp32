#include <string.h>
#include <unity.h>
#include "medicao/escala.h"
#include "medicao/filtro.h"

void setUp(void) {}
void tearDown(void) {}

void test_map_4a20ma_para_faixa_de_engenharia(void) {
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, -50.0, escala_map(4.0,  4.0, 20.0, -50.0, 150.0));
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 150.0, escala_map(20.0, 4.0, 20.0, -50.0, 150.0));
    TEST_ASSERT_DOUBLE_WITHIN(1e-9,  50.0, escala_map(12.0, 4.0, 20.0, -50.0, 150.0));
}

void test_calibracao_aplica_ganho_e_offset(void) {
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 19.18, escala_calibrar(20.0, 0.965, -0.12));
}

void test_valor_fora_da_faixa_fisica_vira_suspeito(void) {
    TEST_ASSERT_EQUAL_STRING("ok",       escala_status(20.0, 1, -10.0, 1, 60.0));
    TEST_ASSERT_EQUAL_STRING("suspeito", escala_status(99.0, 1, -10.0, 1, 60.0));
    TEST_ASSERT_EQUAL_STRING("suspeito", escala_status(-20.0, 1, -10.0, 1, 60.0));
    TEST_ASSERT_EQUAL_STRING("ok",       escala_status(999.0, 0, 0.0, 0, 0.0));
}

void test_ewma_primeira_amostra_passa_direto(void) {
    ewma_t e = {0.0, 0};
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 10.0, filtro_ewma(&e, 10.0, 0.3));
}

void test_ewma_suaviza_a_partir_da_segunda(void) {
    ewma_t e = {0.0, 0};
    filtro_ewma(&e, 10.0, 0.3);
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 13.0, filtro_ewma(&e, 20.0, 0.3));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_map_4a20ma_para_faixa_de_engenharia);
    RUN_TEST(test_calibracao_aplica_ganho_e_offset);
    RUN_TEST(test_valor_fora_da_faixa_fisica_vira_suspeito);
    RUN_TEST(test_ewma_primeira_amostra_passa_direto);
    RUN_TEST(test_ewma_suaviza_a_partir_da_segunda);
    return UNITY_END();
}
