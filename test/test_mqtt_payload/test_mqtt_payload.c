#include <limits.h>
#include <string.h>
#include <unity.h>
#include "rede/mqtt_payload.h"

void setUp(void) {}
void tearDown(void) {}

/*
 * As chaves destes payloads sao contrato: a API e a SPA de monitorizacao ja as
 * consomem. Mudar um nome aqui parte o lado de la sem erro nenhum deste lado,
 * por isso a comparacao e byte a byte e nao "contem mais ou menos isto".
 * Referencia: hub/publicador_mqtt.py.
 */
void test_payload_de_telemetria_bate_com_o_contrato(void) {
    char buf[512];
    mqtt_montar_telemetria(buf, sizeof buf, "2026-07-27T08:00:00-03:00",
                           "temperatura", 19.8, "C", "AREA-EXPURGO", "ok");
    TEST_ASSERT_EQUAL_STRING(
        "{\"timestamp\":\"2026-07-27T08:00:00-03:00\",\"tipo_medida\":\"temperatura\","
        "\"valor\":19.8,\"unidade\":\"C\",\"area_id\":\"AREA-EXPURGO\",\"status\":\"ok\"}", buf);
}

/* Um limite ausente e `null`, nao 0 nem string vazia: zero e um limite legitimo
 * (0 C), e quem le do outro lado tem de conseguir distinguir "sem limite" de
 * "limite em zero". */
void test_limite_ausente_vira_null_no_alarme(void) {
    char buf[512];
    mqtt_montar_alarme(buf, sizeof buf, "SNR-01", "2026-07-27T08:05:00-03:00",
                       "AREA-EXPURGO", "temperatura", "entrada_alarme", "abaixo_limite",
                       1.8, 1, 2.5, 0, 0.0);
    TEST_ASSERT_NOT_NULL(strstr(buf, "\"limite_min\":2.5"));
    TEST_ASSERT_NOT_NULL(strstr(buf, "\"limite_max\":null"));
}

void test_alarme_completo_bate_com_o_contrato(void) {
    char buf[512];
    mqtt_montar_alarme(buf, sizeof buf, "SNR-01", "2026-07-27T08:05:00-03:00",
                       "AREA-EXPURGO", "temperatura", "entrada_alarme", "acima_limite",
                       23.4, 1, 18.0, 1, 22.0);
    TEST_ASSERT_EQUAL_STRING(
        "{\"timestamp\":\"2026-07-27T08:05:00-03:00\",\"sensor_id\":\"SNR-01\","
        "\"area_id\":\"AREA-EXPURGO\",\"tipo_medida\":\"temperatura\","
        "\"tipo_evento\":\"entrada_alarme\",\"tipo_violacao\":\"acima_limite\","
        "\"valor\":23.4,\"limite_min\":18,\"limite_max\":22}", buf);
}

void test_status_diz_online_e_leva_o_que_o_hub_precisa(void) {
    char buf[256];
    mqtt_montar_status(buf, sizeof buf, 12, 3600, 7340032, -62, 1955, 91);
    TEST_ASSERT_EQUAL_STRING(
        "{\"estado\":\"online\",\"config_version_aplicada\":12,\"uptime_s\":3600,"
        "\"sd_livre_kb\":7340032,\"rssi\":-62,"
        "\"heap_int_min_b\":1955,\"heap_dma_min_b\":91}", buf);
}

/*
 * Os dois minimos entram no payload RETIDO, e um payload que nao cabe no
 * buffer nao e publicado — o `coube` devolve -1 e o batimento cala-se. Calar o
 * batimento e exatamente o que este trabalho existe para evitar: um coletor sem
 * status retido e indistinguivel de um coletor morto.
 *
 * Os 256 sao o `char payload[256]` do mqtt_publicar_status, no mqtt_cliente.c;
 * se um dia encolher, e aqui que se ve. Com todos os campos no maximo o pior
 * caso da 178 bytes onde `unsigned long` tem 32 bits (o alvo, e este host) e
 * 218 num LP64 — sobra folga nos dois.
 *
 * Medido com mutantes, e nao contado no papel: com QUATRO campos de heap o
 * pior caso da 234 e ainda passa; so aos seis (262) e que fica vermelho. Ou
 * seja, o buffer NAO e a razao de o payload levar so os dois minimos — os
 * quatro tambem cabiam. A razao esta no mqtt_payload.h e e o contrato com o
 * Hub. Este teste guarda outra coisa: que o payload nao cresca em silencio ate
 * o `coube` devolver -1 e o batimento se calar sem ninguem dar por isso.
 */
void test_status_no_pior_caso_cabe_no_buffer_do_cliente(void) {
    char buf[256];
    TEST_ASSERT_EQUAL_INT(0, mqtt_montar_status(buf, sizeof buf, UINT_MAX, ULONG_MAX,
                                                ULONG_MAX, INT_MIN, ULONG_MAX, ULONG_MAX));
}

/* O LWT e o que o broker publica quando o coletor cai sem se despedir. Tem de
 * ser exactamente o contrario do status, e retido, senao a SPA mostra um
 * coletor morto como vivo ate alguem reiniciar o broker. */
void test_lwt_e_offline(void) {
    TEST_ASSERT_EQUAL_STRING("{\"estado\":\"offline\"}", MQTT_PAYLOAD_LWT);
}

/*
 * Numeros com casas a mais poluem o payload e mudam consoante a plataforma.
 * 74.13 tem de sair "74.13", nao "74.129999999999995".
 */
void test_numeros_saem_curtos_e_estaveis(void) {
    char buf[512];
    mqtt_montar_telemetria(buf, sizeof buf, "T", "temperatura", 74.13, "C", "A", "ok");
    TEST_ASSERT_NOT_NULL(strstr(buf, "\"valor\":74.13"));

    mqtt_montar_telemetria(buf, sizeof buf, "T", "temperatura", -18.0, "C", "A", "ok");
    TEST_ASSERT_NOT_NULL(strstr(buf, "\"valor\":-18"));
}

/* Buffer curto nao pode transbordar nem mentir: devolve -1 e quem chama nao
 * publica lixo truncado, que do outro lado seria JSON invalido. */
void test_buffer_curto_falha_em_vez_de_truncar(void) {
    char buf[16];
    TEST_ASSERT_EQUAL_INT(-1, mqtt_montar_telemetria(buf, sizeof buf,
                                                     "2026-07-27T08:00:00-03:00",
                                                     "temperatura", 19.8, "C",
                                                     "AREA-EXPURGO", "ok"));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_payload_de_telemetria_bate_com_o_contrato);
    RUN_TEST(test_limite_ausente_vira_null_no_alarme);
    RUN_TEST(test_alarme_completo_bate_com_o_contrato);
    RUN_TEST(test_status_diz_online_e_leva_o_que_o_hub_precisa);
    RUN_TEST(test_status_no_pior_caso_cabe_no_buffer_do_cliente);
    RUN_TEST(test_lwt_e_offline);
    RUN_TEST(test_numeros_saem_curtos_e_estaveis);
    RUN_TEST(test_buffer_curto_falha_em_vez_de_truncar);
    return UNITY_END();
}
