#include <string.h>
#include <unity.h>
#include "alarme/detector.h"

void setUp(void) {}
void tearDown(void) {}

static estado_sensor_t novo(void) {
    estado_sensor_t st;
    memset(&st, 0, sizeof st);
    return st;
}

void test_uma_leitura_fora_nao_dispara(void) {
    estado_sensor_t st = novo();
    evento_alarme_t ev = detector_avaliar(&st, 1, 23.0, 1, 18.0, 1, 22.0, 3, 0.0);
    TEST_ASSERT_FALSE(ev.houve_evento);
    TEST_ASSERT_EQUAL_UINT(1, st.contador);
}

void test_tres_leituras_fora_disparam_entrada(void) {
    estado_sensor_t st = novo();
    detector_avaliar(&st, 1, 23.0, 1, 18.0, 1, 22.0, 3, 0.0);
    detector_avaliar(&st, 1, 23.1, 1, 18.0, 1, 22.0, 3, 0.0);
    evento_alarme_t ev = detector_avaliar(&st, 1, 23.2, 1, 18.0, 1, 22.0, 3, 0.0);
    TEST_ASSERT_TRUE(ev.houve_evento);
    TEST_ASSERT_EQUAL_INT(1, ev.tipo_evento);
    TEST_ASSERT_EQUAL_INT(1, ev.tipo_violacao);
    TEST_ASSERT_TRUE(st.em_alarme);
    TEST_ASSERT_EQUAL_UINT(0, st.contador);
}

void test_leitura_dentro_zera_o_contador(void) {
    estado_sensor_t st = novo();
    detector_avaliar(&st, 1, 23.0, 1, 18.0, 1, 22.0, 3, 0.0);
    detector_avaliar(&st, 1, 20.0, 1, 18.0, 1, 22.0, 3, 0.0);
    TEST_ASSERT_EQUAL_UINT(0, st.contador);
}

void test_leitura_nao_ok_e_ignorada(void) {
    estado_sensor_t st = novo();
    evento_alarme_t ev = detector_avaliar(&st, 0, 99.0, 1, 18.0, 1, 22.0, 3, 0.0);
    TEST_ASSERT_FALSE(ev.houve_evento);
    TEST_ASSERT_EQUAL_UINT(0, st.contador);
}

void test_saida_exige_margem(void) {
    estado_sensor_t st = novo();
    st.em_alarme = 1; st.tipo_violacao = 1;
    evento_alarme_t sem_folga = detector_avaliar(&st, 1, 21.9, 1, 18.0, 1, 22.0, 3, 0.5);
    TEST_ASSERT_FALSE(sem_folga.houve_evento);
    evento_alarme_t com_folga = detector_avaliar(&st, 1, 21.4, 1, 18.0, 1, 22.0, 3, 0.5);
    TEST_ASSERT_TRUE(com_folga.houve_evento);
    TEST_ASSERT_EQUAL_INT(2, com_folga.tipo_evento);
    TEST_ASSERT_EQUAL_INT(1, com_folga.tipo_violacao);
    TEST_ASSERT_FALSE(st.em_alarme);
}

void test_abaixo_do_minimo_dispara_abaixo_limite(void) {
    estado_sensor_t st = novo();
    detector_avaliar(&st, 1, 1.0, 1, 2.5, 0, 0.0, 2, 0.0);
    evento_alarme_t ev = detector_avaliar(&st, 1, 1.1, 1, 2.5, 0, 0.0, 2, 0.0);
    TEST_ASSERT_TRUE(ev.houve_evento);
    TEST_ASSERT_EQUAL_INT(2, ev.tipo_violacao);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_uma_leitura_fora_nao_dispara);
    RUN_TEST(test_tres_leituras_fora_disparam_entrada);
    RUN_TEST(test_leitura_dentro_zera_o_contador);
    RUN_TEST(test_leitura_nao_ok_e_ignorada);
    RUN_TEST(test_saida_exige_margem);
    RUN_TEST(test_abaixo_do_minimo_dispara_abaixo_limite);
    return UNITY_END();
}
