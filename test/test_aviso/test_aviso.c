#include <unity.h>

#include "aviso/padrao.h"

void setUp(void) { aviso_limpar(); }
void tearDown(void) {}

/* Sem fontes nao ha som. Parece obvio e e o caso que uma maquina de estados mal
 * inicializada falha: fica no ultimo estado em vez de desligar. */
void test_sem_fontes_fica_calado(void) {
    for (uint32_t t = 0; t < 5000; t += 50) {
        TEST_ASSERT_EQUAL_INT(0, aviso_buzzer_ligado(t));
    }
}

/* Sensor: 200 ligado, 1800 desligado, ciclo de 2 s. */
void test_padrao_do_sensor(void) {
    aviso_sensor("CAM-01", 1, 0);

    TEST_ASSERT_EQUAL_INT(1, aviso_buzzer_ligado(0));
    TEST_ASSERT_EQUAL_INT(1, aviso_buzzer_ligado(199));
    TEST_ASSERT_EQUAL_INT(0, aviso_buzzer_ligado(200));
    TEST_ASSERT_EQUAL_INT(0, aviso_buzzer_ligado(1999));
    /* Segundo ciclo. */
    TEST_ASSERT_EQUAL_INT(1, aviso_buzzer_ligado(2000));
    TEST_ASSERT_EQUAL_INT(0, aviso_buzzer_ligado(2200));
}

/* Sistema: trio de 100/100 e depois 2400 de silencio. Ciclo de 3 s. */
void test_padrao_do_sistema(void) {
    aviso_sistema(1);

    TEST_ASSERT_EQUAL_INT(1, aviso_buzzer_ligado(0));    /* bipe 1 */
    TEST_ASSERT_EQUAL_INT(0, aviso_buzzer_ligado(100));
    TEST_ASSERT_EQUAL_INT(1, aviso_buzzer_ligado(200));  /* bipe 2 */
    TEST_ASSERT_EQUAL_INT(0, aviso_buzzer_ligado(300));
    TEST_ASSERT_EQUAL_INT(1, aviso_buzzer_ligado(400));  /* bipe 3 */
    TEST_ASSERT_EQUAL_INT(0, aviso_buzzer_ligado(500));
    /* Silencio ate ao fim do ciclo. */
    TEST_ASSERT_EQUAL_INT(0, aviso_buzzer_ligado(1500));
    TEST_ASSERT_EQUAL_INT(0, aviso_buzzer_ligado(2999));
    /* Recomeca. */
    TEST_ASSERT_EQUAL_INT(1, aviso_buzzer_ligado(3000));
}

/* Com as duas fontes toca SO o sistema: dois padroes sobrepostos nao se
 * distinguem, e a falta de prova e o problema maior. */
void test_sistema_ganha_ao_sensor(void) {
    aviso_sensor("CAM-01", 1, 0);
    aviso_sistema(1);

    /* Em t=300 o padrao do sensor estaria calado e o do sistema a bipar. */
    TEST_ASSERT_EQUAL_INT(0, aviso_buzzer_ligado(300));
    TEST_ASSERT_EQUAL_INT(1, aviso_buzzer_ligado(400));
    /* Em t=2200 o do sensor estaria calado, o do sistema tambem. */
    TEST_ASSERT_EQUAL_INT(0, aviso_buzzer_ligado(2200));
}

/* Ao sair a falha de sistema, o padrao do sensor recomeca do INICIO. Um bipe
 * cortado a meio le-se como avaria do proprio buzzer. */
void test_ao_sair_o_sistema_o_sensor_recomeca_do_inicio(void) {
    aviso_sensor("CAM-01", 1, 0);
    aviso_sistema(1);
    (void)aviso_buzzer_ligado(1000);

    aviso_sistema(0);
    /* t=5000 e o instante em que o sistema saiu: o sensor comeca aqui. */
    TEST_ASSERT_EQUAL_INT(1, aviso_buzzer_ligado(5000));
    TEST_ASSERT_EQUAL_INT(1, aviso_buzzer_ligado(5199));
    TEST_ASSERT_EQUAL_INT(0, aviso_buzzer_ligado(5200));
}

void test_sensor_que_sai_do_alarme_cala(void) {
    aviso_sensor("CAM-01", 1, 0);
    TEST_ASSERT_EQUAL_INT(1, aviso_buzzer_ligado(0));

    aviso_sensor("CAM-01", 0, 3000);
    TEST_ASSERT_EQUAL_INT(0, aviso_buzzer_ligado(3000));
    TEST_ASSERT_EQUAL_INT(0, aviso_buzzer_ligado(4000));
}

/* Dois sensores em alarme sao uma fonte so para o buzzer — ele nao sabe somar
 * padroes. Sair um deixa o outro a tocar. */
void test_dois_sensores_um_padrao(void) {
    aviso_sensor("CAM-01", 1, 0);
    aviso_sensor("AMB-02", 1, 0);
    TEST_ASSERT_EQUAL_INT(1, aviso_buzzer_ligado(0));

    aviso_sensor("CAM-01", 0, 100);
    TEST_ASSERT_EQUAL_INT(1, aviso_buzzer_ligado(2000));
}

void test_sistema_activo_para_a_ui(void) {
    TEST_ASSERT_EQUAL_INT(0, aviso_sistema_activo());
    aviso_sistema(1);
    TEST_ASSERT_EQUAL_INT(1, aviso_sistema_activo());
    aviso_sistema(0);
    TEST_ASSERT_EQUAL_INT(0, aviso_sistema_activo());
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_sem_fontes_fica_calado);
    RUN_TEST(test_padrao_do_sensor);
    RUN_TEST(test_padrao_do_sistema);
    RUN_TEST(test_sistema_ganha_ao_sensor);
    RUN_TEST(test_ao_sair_o_sistema_o_sensor_recomeca_do_inicio);
    RUN_TEST(test_sensor_que_sai_do_alarme_cala);
    RUN_TEST(test_dois_sensores_um_padrao);
    RUN_TEST(test_sistema_activo_para_a_ui);
    return UNITY_END();
}
