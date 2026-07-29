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
    aviso_sensor("CAM-01", 1);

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
    aviso_sistema(1, 0);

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

/* A falha entra a meio de um ciclo e o trio TEM de sair inteiro. Com o relogio
 * cru (`agora_ms % SIS_CICLO_MS`) entrar a t=450 dava ON de 50 ms e depois 2,4 s
 * de silencio: um chirp solitario, que se le como buzzer avariado e nao como
 * cartao em falta. E o padrao mais urgente dos dois — nao pode ser o unico sem
 * origem. */
void test_trio_do_sistema_completo_seja_qual_for_a_fase(void) {
    aviso_sistema(1, 450);

    TEST_ASSERT_EQUAL_INT(1, aviso_buzzer_ligado(450)); /* bipe 1 inteiro */
    TEST_ASSERT_EQUAL_INT(1, aviso_buzzer_ligado(549));
    TEST_ASSERT_EQUAL_INT(0, aviso_buzzer_ligado(550));
    TEST_ASSERT_EQUAL_INT(0, aviso_buzzer_ligado(649));
    TEST_ASSERT_EQUAL_INT(1, aviso_buzzer_ligado(650)); /* bipe 2 */
    TEST_ASSERT_EQUAL_INT(0, aviso_buzzer_ligado(750));
    TEST_ASSERT_EQUAL_INT(1, aviso_buzzer_ligado(850)); /* bipe 3 */
    TEST_ASSERT_EQUAL_INT(0, aviso_buzzer_ligado(950));
    /* Silencio ate ao fim do ciclo, contado da origem e nao do zero. */
    TEST_ASSERT_EQUAL_INT(0, aviso_buzzer_ligado(3449));
    TEST_ASSERT_EQUAL_INT(1, aviso_buzzer_ligado(3450));
}

/* Com as duas fontes toca SO o sistema: dois padroes sobrepostos nao se
 * distinguem, e a falta de prova e o problema maior. */
void test_sistema_ganha_ao_sensor(void) {
    aviso_sensor("CAM-01", 1);
    aviso_sistema(1, 0);

    /* Em t=300 o padrao do sensor estaria calado e o do sistema a bipar. */
    TEST_ASSERT_EQUAL_INT(0, aviso_buzzer_ligado(300));
    TEST_ASSERT_EQUAL_INT(1, aviso_buzzer_ligado(400));
    /* Em t=2200 o do sensor estaria calado, o do sistema tambem. */
    TEST_ASSERT_EQUAL_INT(0, aviso_buzzer_ligado(2200));
}

/* Ao sair a falha de sistema, o padrao do sensor recomeca do INICIO. Um bipe
 * cortado a meio le-se como avaria do proprio buzzer. */
void test_ao_sair_o_sistema_o_sensor_recomeca_do_inicio(void) {
    aviso_sensor("CAM-01", 1);
    /* O sensor tem de ter TOCADO antes: e a origem fixada aqui que o sistema
     * tem de deitar fora ao assumir. Sem esta chamada nada foi fixado, e o
     * teste passa na mesma com o reset removido — passou. */
    TEST_ASSERT_EQUAL_INT(1, aviso_buzzer_ligado(0));

    aviso_sistema(1, 0);
    (void)aviso_buzzer_ligado(1000);

    aviso_sistema(0, 0);
    /* t=5000 e o instante em que o sistema saiu: o sensor comeca aqui. */
    TEST_ASSERT_EQUAL_INT(1, aviso_buzzer_ligado(5000));
    TEST_ASSERT_EQUAL_INT(1, aviso_buzzer_ligado(5199));
    TEST_ASSERT_EQUAL_INT(0, aviso_buzzer_ligado(5200));
}

void test_sensor_que_sai_do_alarme_cala(void) {
    aviso_sensor("CAM-01", 1);
    TEST_ASSERT_EQUAL_INT(1, aviso_buzzer_ligado(0));

    aviso_sensor("CAM-01", 0);
    TEST_ASSERT_EQUAL_INT(0, aviso_buzzer_ligado(3000));
    TEST_ASSERT_EQUAL_INT(0, aviso_buzzer_ligado(4000));
}

/* Dois sensores em alarme sao uma fonte so para o buzzer — ele nao sabe somar
 * padroes. Sair um deixa o outro a tocar. */
void test_dois_sensores_um_padrao(void) {
    aviso_sensor("CAM-01", 1);
    aviso_sensor("AMB-02", 1);
    TEST_ASSERT_EQUAL_INT(1, aviso_buzzer_ligado(0));

    aviso_sensor("CAM-01", 0);
    TEST_ASSERT_EQUAL_INT(1, aviso_buzzer_ligado(2000));
}

void test_sistema_activo_para_a_ui(void) {
    TEST_ASSERT_EQUAL_INT(0, aviso_sistema_activo());
    aviso_sistema(1, 0);
    TEST_ASSERT_EQUAL_INT(1, aviso_sistema_activo());
    aviso_sistema(0, 0);
    TEST_ASSERT_EQUAL_INT(0, aviso_sistema_activo());
}

/* B e o default: quem nunca recebeu config comporta-se como B. */
void test_default_e_rearmar(void) {
    aviso_sensor("CAM-01", 1);
    aviso_silenciar(1000);

    TEST_ASSERT_EQUAL_INT(0, aviso_buzzer_ligado(2000));
    /* Um segundo antes do prazo, ainda calado. */
    TEST_ASSERT_EQUAL_INT(0, aviso_buzzer_ligado(1000 + AVISO_REARME_MS - 1000));
    /* Cumprido o prazo, volta. */
    TEST_ASSERT_EQUAL_INT(1, aviso_buzzer_ligado(1000 + AVISO_REARME_MS));
}

void test_politica_c_nao_rearma_com_o_tempo(void) {
    aviso_definir_politica("CAM-01", AVISO_SILENCIO_ATE_SAIR);
    aviso_sensor("CAM-01", 1);
    aviso_silenciar(1000);

    /* Uma hora depois continua calado: a politica C so espera pela condicao. */
    TEST_ASSERT_EQUAL_INT(0, aviso_buzzer_ligado(1000 + 3600U * 1000U));
}

/* O T11 pode trocar a politica com um silencio ja activo. A C guarda prazo 0; se
 * a B lesse esse 0 como um prazo, ele estaria vencido ha 49 dias e o sensor
 * voltava a tocar no tick seguinte a troca. Falha para o lado seguro (toca a
 * mais), mas e uma armadilha a espera no caminho do T11. */
void test_trocar_c_para_b_nao_cancela_o_silencio(void) {
    aviso_definir_politica("CAM-01", AVISO_SILENCIO_ATE_SAIR);
    aviso_sensor("CAM-01", 1);
    aviso_silenciar(1000);

    aviso_definir_politica("CAM-01", AVISO_SILENCIO_REARMA);
    TEST_ASSERT_EQUAL_INT(0, aviso_buzzer_ligado(2000));
}

/* Um id maior do que AVISO_ID entra truncado. Se a busca comparasse a string
 * toda nunca casava com a propria entrada: cada chamada criava mais uma, as 24
 * fatias enchiam-se em 24 s a 1 Hz e a partir dai o modulo ficava surdo para
 * todos os outros sensores. Nao acontece hoje — todos os chamadores guardam os
 * ids em char[48] — mas o aviso_definir_politica passa a ser alimentado pela
 * config do Odoo no T11, que nao da garantia nenhuma. */
void test_id_longo_casa_com_a_propria_entrada(void) {
    static const char longo[] =
        "SENSOR-COM-UM-NOME-ABSURDAMENTE-COMPRIDO-VINDO-DA-CONFIG-001";

    aviso_definir_politica(longo, AVISO_SILENCIO_ATE_SAIR);
    aviso_sensor(longo, 1);
    aviso_silenciar(1000);

    /* Se casou, o alarme caiu na entrada que ja tinha a politica C e o silencio
     * nao expira. Com uma entrada duplicada a segunda teria ficado com a B (o
     * default) e isto voltava a tocar ao fim dos 10 min. */
    TEST_ASSERT_EQUAL_INT(0, aviso_buzzer_ligado(1000 + AVISO_REARME_MS));
}

/* Sair e voltar e informacao nova: volta a tocar nas DUAS politicas. */
void test_borda_de_subida_rearma_qualquer_politica(void) {
    aviso_definir_politica("CAM-01", AVISO_SILENCIO_ATE_SAIR);
    aviso_sensor("CAM-01", 1);
    aviso_silenciar(1000);
    TEST_ASSERT_EQUAL_INT(0, aviso_buzzer_ligado(2000));

    aviso_sensor("CAM-01", 0);  /* sai */
    aviso_sensor("CAM-01", 1);  /* volta */
    TEST_ASSERT_EQUAL_INT(1, aviso_buzzer_ligado(4000));
}

/* Silenciar nao alcanca quem nao estava a tocar: um sensor que entre em alarme
 * DEPOIS do toque tem de soar. */
void test_silenciar_nao_alcanca_alarme_futuro(void) {
    aviso_sensor("CAM-01", 1);
    /* O AMB-02 ja e CONHECIDO e esta calmo quando o botao e premido: a esteira
     * chama por todos os sensores a cada ciclo, nao so pelos que alarmam. Sem
     * esta linha o teste so cobria o sensor que nasce depois do silencio, que e
     * o caso facil. */
    aviso_sensor("AMB-02", 0);
    aviso_silenciar(1000);

    aviso_sensor("AMB-02", 1);
    TEST_ASSERT_EQUAL_INT(1, aviso_buzzer_ligado(2000));
}

/* O contador de ms do ESP volta a zero aos 49,7 dias. A subtraccao sem sinal ja
 * trata isso; uma guarda do genero `if (agora_ms < origem)` reintroduz o bug —
 * ja foi enviada e revertida uma vez. */
void test_padrao_sobrevive_a_volta_do_relogio(void) {
    const uint32_t antes = 0xFFFFFF00U; /* 256 ms antes da volta */
    aviso_sensor("CAM-01", 1);
    TEST_ASSERT_EQUAL_INT(1, aviso_buzzer_ligado(antes)); /* fixa a origem aqui */

    /* Ja do outro lado da volta: 256 ms decorridos, fora dos 200 de bipe. */
    TEST_ASSERT_EQUAL_INT(0, aviso_buzzer_ligado(0));
    /* 2000 ms depois da origem: ciclo novo, volta a ligar. */
    TEST_ASSERT_EQUAL_INT(1, aviso_buzzer_ligado(antes + 2000U));
}

/* O botao nao cala o sistema. E a razao de o rotulo dizer "(sensores)". */
void test_silenciar_nao_cala_o_sistema(void) {
    aviso_sistema(1, 0);
    aviso_silenciar(1000);

    TEST_ASSERT_EQUAL_INT(1, aviso_buzzer_ligado(3000));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_sem_fontes_fica_calado);
    RUN_TEST(test_padrao_do_sensor);
    RUN_TEST(test_padrao_do_sistema);
    RUN_TEST(test_trio_do_sistema_completo_seja_qual_for_a_fase);
    RUN_TEST(test_sistema_ganha_ao_sensor);
    RUN_TEST(test_ao_sair_o_sistema_o_sensor_recomeca_do_inicio);
    RUN_TEST(test_sensor_que_sai_do_alarme_cala);
    RUN_TEST(test_dois_sensores_um_padrao);
    RUN_TEST(test_sistema_activo_para_a_ui);
    RUN_TEST(test_default_e_rearmar);
    RUN_TEST(test_politica_c_nao_rearma_com_o_tempo);
    RUN_TEST(test_trocar_c_para_b_nao_cancela_o_silencio);
    RUN_TEST(test_id_longo_casa_com_a_propria_entrada);
    RUN_TEST(test_borda_de_subida_rearma_qualquer_politica);
    RUN_TEST(test_silenciar_nao_alcanca_alarme_futuro);
    RUN_TEST(test_padrao_sobrevive_a_volta_do_relogio);
    RUN_TEST(test_silenciar_nao_cala_o_sistema);
    return UNITY_END();
}
