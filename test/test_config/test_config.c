/*
 * Agente de configuracao — a parte PURA, no host.
 *
 * O parse e a regra de versao nao tocam em NVS nem em MQTT, e sao o unico sitio
 * onde texto vindo de fora entra no firmware. Duas coisas se provam aqui:
 *
 *  1. As chaves OPCIONAIS do serializador do Odoo, uma a uma. O serializador
 *     omite `map`, `faixa_*` e `filtro` conforme os flags do cadastro, e emite
 *     `null` em `area_id`/`tipo_medida` quando a relacao esta vazia — cada uma
 *     dessas ausencias tem um teste proprio, porque um parser que so foi visto
 *     com o payload completo nao foi visto.
 *
 *  2. Que uma config MA nao substitui a boa. O valor de retorno nao chega:
 *     estes testes conferem os campos da vigente DEPOIS da rejeicao. Um coletor
 *     que aceita `coletor_id: ".."` nao devolve erro — escreve prova assinada
 *     num caminho que nao e o dele.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unity.h>

#include "rede/config_agente.h"

/* Envelope completo, na forma exacta que o api/config_publisher.py tem de
 * produzir. Os testes das chaves opcionais derivam deste, tirando uma de cada
 * vez, para que a diferenca entre o caso bom e o caso em prova seja so ela. */
#define CANAL_CHEIO \
    "{\"ch\":1,\"sensor_id\":\"SNR-EXP-TEMP-01\",\"area_id\":\"AREA-EXPURGO\"," \
    "\"tipo_medida\":\"temperatura\",\"unidade\":\"C\",\"protocolo_origem\":\"4-20ma\"," \
    "\"map\":{\"in\":[4,20],\"out\":[-50,150]},\"faixa_min\":-40.0,\"faixa_max\":140.0," \
    "\"filtro\":{\"tipo\":\"ewma\",\"alpha\":0.3}," \
    "\"calibracao\":{\"cert_ver\":3,\"ganho\":0.965,\"offset\":-0.12}," \
    "\"limite_min\":18.0,\"limite_max\":22.0}"

#define ENVELOPE(versao, canais) \
    "{\"config_version\":" versao ",\"coletor_id\":\"COL-TEST-01\"," \
    "\"hub_id\":\"HUB-TEST-01\",\"cliente_id\":\"CLI-000123\"," \
    "\"site_id\":\"SITE-0001\",\"timezone_offset\":\"-03:00\"," \
    "\"intervalo_leitura_s\":60,\"alarme_n\":3,\"alarme_margem\":0.0," \
    "\"canais\":[" canais "]}"

static const char *J_CHEIO = ENVELOPE("7", CANAL_CHEIO);

/* O coletor_id do TOPICO subscrito — no alvo vem do mqtt_coletor_id(). Tem de
 * bater com o `coletor_id` de dentro da config, senao o aparelho selava prova
 * em nome de outro. */
#define REF "COL-TEST-01"

static int parse(const char *j, config_t *c) {
    return config_parse(j, strlen(j), c);
}

void setUp(void) {}
void tearDown(void) {}

/* --- envelope e canal completos ------------------------------------------ */

void test_parse_de_config_completa(void) {
    config_t c;
    TEST_ASSERT_EQUAL_INT(0, parse(J_CHEIO, &c));
    TEST_ASSERT_EQUAL_UINT(7, c.config_version);
    TEST_ASSERT_EQUAL_UINT(60, c.intervalo_leitura_s);
    TEST_ASSERT_EQUAL_UINT(3, c.alarme_n);
    TEST_ASSERT_EQUAL_STRING("COL-TEST-01", c.coletor_id);
    TEST_ASSERT_EQUAL_STRING("HUB-TEST-01", c.hub_id);
    TEST_ASSERT_EQUAL_STRING("CLI-000123", c.cliente_id);
    TEST_ASSERT_EQUAL_STRING("SITE-0001", c.site_id);
    TEST_ASSERT_EQUAL_STRING("-03:00", c.tz_offset);
    TEST_ASSERT_EQUAL_UINT(1, c.n_canais);

    const canal_cfg_t *k = &c.canais[0];
    TEST_ASSERT_EQUAL_UINT8(1, k->canal);
    TEST_ASSERT_EQUAL_STRING("SNR-EXP-TEMP-01", k->sensor_id);
    TEST_ASSERT_EQUAL_STRING("AREA-EXPURGO", k->area_id);
    TEST_ASSERT_EQUAL_STRING("temperatura", k->tipo_medida);
    TEST_ASSERT_EQUAL_STRING("C", k->unidade);
    TEST_ASSERT_EQUAL_STRING("4-20ma", k->protocolo_origem);
    TEST_ASSERT_TRUE(k->tem_map);
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 4.0, k->map_in[0]);
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 20.0, k->map_in[1]);
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, -50.0, k->map_out[0]);
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 150.0, k->map_out[1]);
    TEST_ASSERT_TRUE(k->tem_faixa_min);
    TEST_ASSERT_TRUE(k->tem_faixa_max);
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, -40.0, k->faixa_min);
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 140.0, k->faixa_max);
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 0.3, k->alpha);
    TEST_ASSERT_EQUAL_INT(3, k->cert_ver);
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 0.965, k->cal_ganho);
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, -0.12, k->cal_offset);
    TEST_ASSERT_TRUE(k->tem_min);
    TEST_ASSERT_TRUE(k->tem_max);
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 18.0, k->limite_min);
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 22.0, k->limite_max);
}

/*
 * A CONDICAO REAL DO MQTT: `ev->data` nao e uma string — nao tem NUL no fim, e
 * o que vem a seguir no buffer do cliente e outra coisa qualquer. Se o parse
 * dependesse do terminador em vez do comprimento, isto lia para la do payload:
 * no host da lixo, no alvo da um payload que "as vezes" e invalido.
 */
void test_payload_sem_terminador_respeita_o_comprimento(void) {
    size_t n = strlen(J_CHEIO);
    char *buf = malloc(n + 8);
    TEST_ASSERT_NOT_NULL(buf);
    memcpy(buf, J_CHEIO, n);
    memcpy(buf + n, "XXXXXXX", 7); /* nada de NUL: lixo colado ao payload */

    config_t c;
    int r = config_parse(buf, n, &c);
    free(buf);
    TEST_ASSERT_EQUAL_INT(0, r);
    TEST_ASSERT_EQUAL_STRING("COL-TEST-01", c.coletor_id);
}

/* --- chaves opcionais, uma de cada vez ----------------------------------- */

void test_map_ausente_desliga_a_escala(void) {
    static const char *j = ENVELOPE("7",
        "{\"ch\":1,\"sensor_id\":\"S1\",\"area_id\":\"A\",\"tipo_medida\":\"temperatura\","
        "\"unidade\":\"C\",\"protocolo_origem\":\"4-20ma\","
        "\"calibracao\":{\"cert_ver\":0,\"ganho\":1.0,\"offset\":0.0}}");
    config_t c;
    TEST_ASSERT_EQUAL_INT(0, parse(j, &c));
    TEST_ASSERT_FALSE(c.canais[0].tem_map);
}

void test_faixa_ausente_desliga_o_gate(void) {
    static const char *j = ENVELOPE("7",
        "{\"ch\":1,\"sensor_id\":\"S1\",\"area_id\":\"A\",\"tipo_medida\":\"temperatura\","
        "\"unidade\":\"C\",\"protocolo_origem\":\"4-20ma\","
        "\"map\":{\"in\":[4,20],\"out\":[-50,150]},"
        "\"calibracao\":{\"cert_ver\":0,\"ganho\":1.0,\"offset\":0.0}}");
    config_t c;
    TEST_ASSERT_EQUAL_INT(0, parse(j, &c));
    TEST_ASSERT_FALSE(c.canais[0].tem_faixa_min);
    TEST_ASSERT_FALSE(c.canais[0].tem_faixa_max);
}

void test_filtro_ausente_da_alpha_zero(void) {
    static const char *j = ENVELOPE("7",
        "{\"ch\":1,\"sensor_id\":\"S1\",\"area_id\":\"A\",\"tipo_medida\":\"temperatura\","
        "\"unidade\":\"C\",\"protocolo_origem\":\"4-20ma\","
        "\"calibracao\":{\"cert_ver\":0,\"ganho\":1.0,\"offset\":0.0}}");
    config_t c;
    TEST_ASSERT_EQUAL_INT(0, parse(j, &c));
    TEST_ASSERT_DOUBLE_WITHIN(1e-12, 0.0, c.canais[0].alpha);
}

void test_calibracao_ausente_e_neutra(void) {
    static const char *j = ENVELOPE("7",
        "{\"ch\":1,\"sensor_id\":\"S1\",\"area_id\":\"A\",\"tipo_medida\":\"temperatura\","
        "\"unidade\":\"C\",\"protocolo_origem\":\"4-20ma\"}");
    config_t c;
    TEST_ASSERT_EQUAL_INT(0, parse(j, &c));
    TEST_ASSERT_EQUAL_INT(0, c.canais[0].cert_ver);
    TEST_ASSERT_DOUBLE_WITHIN(1e-12, 1.0, c.canais[0].cal_ganho);
    TEST_ASSERT_DOUBLE_WITHIN(1e-12, 0.0, c.canais[0].cal_offset);
}

void test_limites_ausentes_nao_criam_limiar(void) {
    static const char *j = ENVELOPE("7",
        "{\"ch\":1,\"sensor_id\":\"S1\",\"area_id\":\"A\",\"tipo_medida\":\"temperatura\","
        "\"unidade\":\"C\",\"protocolo_origem\":\"4-20ma\"}");
    config_t c;
    TEST_ASSERT_EQUAL_INT(0, parse(j, &c));
    TEST_ASSERT_FALSE(c.canais[0].tem_min);
    TEST_ASSERT_FALSE(c.canais[0].tem_max);
}

void test_limite_so_de_um_lado(void) {
    static const char *j = ENVELOPE("7",
        "{\"ch\":1,\"sensor_id\":\"S1\",\"area_id\":\"A\","
        "\"tipo_medida\":\"pressao_diferencial\",\"unidade\":\"Pa\","
        "\"protocolo_origem\":\"4-20ma\",\"limite_min\":2.5}");
    config_t c;
    TEST_ASSERT_EQUAL_INT(0, parse(j, &c));
    TEST_ASSERT_TRUE(c.canais[0].tem_min);
    TEST_ASSERT_FALSE(c.canais[0].tem_max);
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 2.5, c.canais[0].limite_min);
}

/* O serializador emite `None` quando a relacao do Odoo esta vazia. Nao pode
 * cair, e sobretudo nao pode deixar "(null)" ir parar a uma linha assinada. */
void test_area_id_nulo_fica_vazio(void) {
    static const char *j = ENVELOPE("7",
        "{\"ch\":1,\"sensor_id\":\"S1\",\"area_id\":null,"
        "\"tipo_medida\":\"temperatura\",\"unidade\":\"C\","
        "\"protocolo_origem\":\"4-20ma\"}");
    config_t c;
    TEST_ASSERT_EQUAL_INT(0, parse(j, &c));
    TEST_ASSERT_EQUAL_STRING("", c.canais[0].area_id);
}

void test_tipo_medida_nulo_fica_vazio(void) {
    static const char *j = ENVELOPE("7",
        "{\"ch\":1,\"sensor_id\":\"S1\",\"area_id\":\"A\",\"tipo_medida\":null,"
        "\"unidade\":\"C\",\"protocolo_origem\":\"4-20ma\"}");
    config_t c;
    TEST_ASSERT_EQUAL_INT(0, parse(j, &c));
    TEST_ASSERT_EQUAL_STRING("", c.canais[0].tipo_medida);
}

/* `registro` so existe para o driver `generico`. Esta placa nao o usa; recusar
 * a config por causa dele seria recusar um cadastro legitimo. */
void test_registro_e_ignorado_e_nao_rejeita(void) {
    static const char *j = ENVELOPE("7",
        "{\"ch\":1,\"sensor_id\":\"S1\",\"area_id\":\"A\",\"tipo_medida\":\"temperatura\","
        "\"unidade\":\"C\",\"protocolo_origem\":\"4-20ma\",\"registro\":40001}");
    config_t c;
    TEST_ASSERT_EQUAL_INT(0, parse(j, &c));
    TEST_ASSERT_EQUAL_UINT(1, c.n_canais);
}

/* --- rejeicoes ------------------------------------------------------------ */

void test_json_invalido_e_rejeitado(void) {
    config_t c;
    TEST_ASSERT_EQUAL_INT(-1, config_parse("{nao e json", 11, &c));
}

void test_sem_config_version_e_rejeitado(void) {
    static const char *j =
        "{\"coletor_id\":\"COL-TEST-01\",\"hub_id\":\"HUB-TEST-01\","
        "\"cliente_id\":\"CLI-000123\",\"site_id\":\"SITE-0001\",\"canais\":[]}";
    config_t c;
    TEST_ASSERT_EQUAL_INT(-1, parse(j, &c));
}

/* 17 canais: recusar a config inteira, nunca truncar. Um canal deixado de fora
 * em silencio e um sensor que deixa de ser registado sem ninguem dar por isso. */
void test_dezassete_canais_sao_rejeitados(void) {
    char j[8192];
    size_t n = 0;
    n += (size_t)snprintf(j + n, sizeof j - n,
                          "{\"config_version\":7,\"coletor_id\":\"COL-TEST-01\","
                          "\"hub_id\":\"HUB-TEST-01\",\"cliente_id\":\"CLI-000123\","
                          "\"site_id\":\"SITE-0001\",\"canais\":[");
    for (int i = 1; i <= 17; i++) {
        n += (size_t)snprintf(j + n, sizeof j - n,
                              "%s{\"ch\":%d,\"sensor_id\":\"S%d\",\"area_id\":\"A\","
                              "\"tipo_medida\":\"temperatura\",\"unidade\":\"C\","
                              "\"protocolo_origem\":\"4-20ma\"}",
                              i == 1 ? "" : ",", i, i);
    }
    n += (size_t)snprintf(j + n, sizeof j - n, "]}");
    config_t c;
    TEST_ASSERT_EQUAL_INT(-1, config_parse(j, n, &c));
}

void test_dezasseis_canais_passam(void) {
    char j[8192];
    size_t n = 0;
    n += (size_t)snprintf(j + n, sizeof j - n,
                          "{\"config_version\":7,\"coletor_id\":\"COL-TEST-01\","
                          "\"hub_id\":\"HUB-TEST-01\",\"cliente_id\":\"CLI-000123\","
                          "\"site_id\":\"SITE-0001\",\"canais\":[");
    for (int i = 1; i <= 16; i++) {
        n += (size_t)snprintf(j + n, sizeof j - n,
                              "%s{\"ch\":%d,\"sensor_id\":\"S%d\",\"area_id\":\"A\","
                              "\"tipo_medida\":\"temperatura\",\"unidade\":\"C\","
                              "\"protocolo_origem\":\"4-20ma\"}",
                              i == 1 ? "" : ",", i, i);
    }
    n += (size_t)snprintf(j + n, sizeof j - n, "]}");
    config_t c;
    TEST_ASSERT_EQUAL_INT(0, config_parse(j, n, &c));
    TEST_ASSERT_EQUAL_UINT(16, c.n_canais);
}

/*
 * O tecto do payload tem de caber o PIOR CASO LEGITIMO: 16 canais com todas as
 * chaves e todos os campos de texto no comprimento maximo. Um tecto curto
 * demais nao se ve em bancada — ve-se no cliente com o cadastro grande, e o
 * sintoma e o coletor ficar preso na config anterior sem nada aparecer partido.
 */
void test_dezasseis_canais_no_maximo_cabem_no_tecto(void) {
    static char j[CONFIG_JSON_MAX + 4096];
    char sensor[48], area[48], tipo[32];
    memset(sensor, 'S', sizeof sensor - 1); sensor[sizeof sensor - 1] = '\0';
    memset(area, 'A', sizeof area - 1);     area[sizeof area - 1] = '\0';
    memset(tipo, 'T', sizeof tipo - 1);     tipo[sizeof tipo - 1] = '\0';

    size_t n = 0;
    n += (size_t)snprintf(j + n, sizeof j - n,
                          "{\"config_version\":7,\"coletor_id\":\"COL-ESP32-01\","
                          "\"hub_id\":\"HUB-0001A2F3\",\"cliente_id\":\"CLI-000123\","
                          "\"site_id\":\"SITE-0001\",\"timezone_offset\":\"-03:00\","
                          "\"intervalo_leitura_s\":60,\"alarme_n\":3,"
                          "\"alarme_margem\":0.0,\"canais\":[");
    for (int i = 1; i <= 16; i++) {
        n += (size_t)snprintf(j + n, sizeof j - n,
            "%s{\"ch\":%d,\"sensor_id\":\"%s\",\"area_id\":\"%s\",\"tipo_medida\":\"%s\","
            "\"unidade\":\"microsievert\",\"protocolo_origem\":\"4-20ma-hart\","
            "\"map\":{\"in\":[4,20],\"out\":[-50,150]},"
            "\"faixa_min\":-40.0,\"faixa_max\":140.0,"
            "\"filtro\":{\"tipo\":\"ewma\",\"alpha\":0.3},"
            "\"calibracao\":{\"cert_ver\":3,\"ganho\":0.965,\"offset\":-0.12},"
            "\"limite_min\":18.0,\"limite_max\":22.0}",
            i == 1 ? "" : ",", i, sensor, area, tipo);
    }
    n += (size_t)snprintf(j + n, sizeof j - n, "]}");

    TEST_ASSERT_TRUE_MESSAGE(n <= CONFIG_JSON_MAX,
                             "CONFIG_JSON_MAX nao cobre o pior caso legitimo");
    config_t c;
    TEST_ASSERT_EQUAL_INT(0, config_parse(j, n, &c));
    TEST_ASSERT_EQUAL_UINT(16, c.n_canais);
}

/* Config PERFEITAMENTE valida, so grande de mais. Se o payload fosse invalido
 * por outra razao, este teste passava sem nunca exercitar o tecto. */
void test_payload_acima_do_tecto_e_rejeitado(void) {
    static char j[CONFIG_JSON_MAX + 64];
    size_t n = strlen(J_CHEIO);
    memcpy(j, J_CHEIO, n);
    memset(j + n, ' ', sizeof j - n); /* espaco a mais: JSON legal, so comprido */

    config_t so_para_provar_que_e_boa;
    TEST_ASSERT_EQUAL_INT(0, config_parse(j, n, &so_para_provar_que_e_boa));

    config_t c;
    TEST_ASSERT_EQUAL_INT(-1, config_parse(j, sizeof j, &c));
}

/* Um '\n' num campo que vai para o cabecalho canonico FORJA uma linha de
 * cabecalho dentro de um ficheiro que a seguir e assinado. */
void test_quebra_de_linha_num_campo_e_rejeitada(void) {
    static const char *j = ENVELOPE("7",
        "{\"ch\":1,\"sensor_id\":\"S1\\n# cliente_id: OUTRO\",\"area_id\":\"A\","
        "\"tipo_medida\":\"temperatura\",\"unidade\":\"C\","
        "\"protocolo_origem\":\"4-20ma\"}");
    config_t c;
    TEST_ASSERT_EQUAL_INT(-1, parse(j, &c));
}

void test_retorno_de_carro_no_timezone_e_rejeitado(void) {
    static const char *j =
        "{\"config_version\":7,\"coletor_id\":\"COL-TEST-01\",\"hub_id\":\"HUB-TEST-01\","
        "\"cliente_id\":\"CLI-000123\",\"site_id\":\"SITE-0001\","
        "\"timezone_offset\":\"-03:00\\r\",\"canais\":[]}";
    config_t c;
    TEST_ASSERT_EQUAL_INT(-1, parse(j, &c));
}

void test_barra_vertical_num_campo_e_rejeitada(void) {
    static const char *j = ENVELOPE("7",
        "{\"ch\":1,\"sensor_id\":\"S1|forjado\",\"area_id\":\"A\","
        "\"tipo_medida\":\"temperatura\",\"unidade\":\"C\","
        "\"protocolo_origem\":\"4-20ma\"}");
    config_t c;
    TEST_ASSERT_EQUAL_INT(-1, parse(j, &c));
}

void test_topo_que_nao_e_objecto_e_rejeitado(void) {
    config_t c;
    TEST_ASSERT_EQUAL_INT(-1, config_parse("[1,2]", 5, &c));
}

void test_config_version_como_texto_e_rejeitada(void) {
    static const char *j =
        "{\"config_version\":\"7\",\"coletor_id\":\"COL-TEST-01\","
        "\"hub_id\":\"HUB-TEST-01\",\"cliente_id\":\"CLI-000123\","
        "\"site_id\":\"SITE-0001\",\"canais\":[]}";
    config_t c;
    TEST_ASSERT_EQUAL_INT(-1, parse(j, &c));
}

void test_config_version_negativa_e_rejeitada(void) {
    static const char *j =
        "{\"config_version\":-1,\"coletor_id\":\"COL-TEST-01\","
        "\"hub_id\":\"HUB-TEST-01\",\"cliente_id\":\"CLI-000123\","
        "\"site_id\":\"SITE-0001\",\"canais\":[]}";
    config_t c;
    TEST_ASSERT_EQUAL_INT(-1, parse(j, &c));
}

/* Num campo de canal e nao num dos quatro ids: la o valor cairia na mesma pela
 * regra do segmento vazio, e o teste passaria sem provar nada sobre o tipo. */
void test_texto_que_nao_e_texto_e_rejeitado(void) {
    static const char *j = ENVELOPE("7",
        "{\"ch\":1,\"sensor_id\":\"S1\",\"area_id\":\"A\","
        "\"tipo_medida\":\"temperatura\",\"unidade\":5,"
        "\"protocolo_origem\":\"4-20ma\"}");
    config_t c;
    TEST_ASSERT_EQUAL_INT(-1, parse(j, &c));
}

/* Idem para os numeros: em `config_version` a ausencia ja derruba o parse por
 * outra via, portanto o tipo tem de ser provado num campo OPCIONAL. */
void test_numero_que_nao_e_numero_e_rejeitado(void) {
    static const char *j =
        "{\"config_version\":7,\"coletor_id\":\"COL-TEST-01\",\"hub_id\":\"HUB-TEST-01\","
        "\"cliente_id\":\"CLI-000123\",\"site_id\":\"SITE-0001\","
        "\"alarme_n\":\"3\",\"canais\":[]}";
    config_t c;
    TEST_ASSERT_EQUAL_INT(-1, parse(j, &c));
}

/* Um intervalo de 0 s poe a tarefa de coleta a girar sem pausa; um N=0 tira ao
 * detector exactamente a histerese que ele existe para dar. */
void test_intervalo_zero_e_rejeitado(void) {
    static const char *j =
        "{\"config_version\":7,\"coletor_id\":\"COL-TEST-01\",\"hub_id\":\"HUB-TEST-01\","
        "\"cliente_id\":\"CLI-000123\",\"site_id\":\"SITE-0001\","
        "\"intervalo_leitura_s\":0,\"canais\":[]}";
    config_t c;
    TEST_ASSERT_EQUAL_INT(-1, parse(j, &c));
}

void test_alarme_n_zero_e_rejeitado(void) {
    static const char *j =
        "{\"config_version\":7,\"coletor_id\":\"COL-TEST-01\",\"hub_id\":\"HUB-TEST-01\","
        "\"cliente_id\":\"CLI-000123\",\"site_id\":\"SITE-0001\","
        "\"alarme_n\":0,\"canais\":[]}";
    config_t c;
    TEST_ASSERT_EQUAL_INT(-1, parse(j, &c));
}

void test_canal_sem_sensor_id_e_rejeitado(void) {
    static const char *j = ENVELOPE("7",
        "{\"ch\":1,\"area_id\":\"A\",\"tipo_medida\":\"temperatura\","
        "\"unidade\":\"C\",\"protocolo_origem\":\"4-20ma\"}");
    config_t c;
    TEST_ASSERT_EQUAL_INT(-1, parse(j, &c));
}

/* `ch` e 1-based e vai para o registo do Modbus: 0 leria o registo -1. */
void test_canal_zero_e_rejeitado(void) {
    static const char *j = ENVELOPE("7",
        "{\"ch\":0,\"sensor_id\":\"S1\",\"area_id\":\"A\","
        "\"tipo_medida\":\"temperatura\",\"unidade\":\"C\","
        "\"protocolo_origem\":\"4-20ma\"}");
    config_t c;
    TEST_ASSERT_EQUAL_INT(-1, parse(j, &c));
}

void test_map_com_tres_valores_e_rejeitado(void) {
    static const char *j = ENVELOPE("7",
        "{\"ch\":1,\"sensor_id\":\"S1\",\"area_id\":\"A\","
        "\"tipo_medida\":\"temperatura\",\"unidade\":\"C\","
        "\"protocolo_origem\":\"4-20ma\",\"map\":{\"in\":[4,20,30],\"out\":[-50,150]}}");
    config_t c;
    TEST_ASSERT_EQUAL_INT(-1, parse(j, &c));
}

/* alpha fora de (0,1] nao e um EWMA: 1.5 amplifica o ruido em vez de o filtrar. */
void test_alpha_fora_da_gama_e_rejeitado(void) {
    static const char *j = ENVELOPE("7",
        "{\"ch\":1,\"sensor_id\":\"S1\",\"area_id\":\"A\","
        "\"tipo_medida\":\"temperatura\",\"unidade\":\"C\","
        "\"protocolo_origem\":\"4-20ma\",\"filtro\":{\"tipo\":\"ewma\",\"alpha\":1.5}}");
    config_t c;
    TEST_ASSERT_EQUAL_INT(-1, parse(j, &c));
}

/*
 * INTERRUPTOR REMOTO. 200 bytes de '[' num topico retido: passa o tecto de
 * comprimento, chega inteiro, e o cJSON desce um nivel de recursao por cada um
 * sem precisar de fechar nenhum. Medido no host: 28 976 bytes de pilha, 145
 * B/nivel. No xtensa a moldura do `parse_value` sao 64 bytes e o handler corre
 * na tarefa do esp-mqtt, que tem 6144 — ou seja ~60-80 niveis ate ao panico.
 * Panico -> reinicio -> o broker reentrega a mensagem RETIDA -> ciclo, ate
 * alguem limpar o topico. O CJSON_NESTING_LIMIT do proprio cJSON e 1000, cerca
 * de 15x tarde de mais para servir de alguma coisa.
 */
/*
 * O payload e uma config PERFEITAMENTE VALIDA com 200 niveis de aninhamento
 * numa chave que o parser nem le. Escrito assim de proposito: 200 '[' soltos
 * tambem rebentam a pilha, mas o cJSON recusa-os por desequilibrio e o teste
 * passaria com guarda ou sem ela — nao provava nada. Aqui, sem a guarda, o
 * parse desce os 200 niveis e devolve 0.
 */
void test_aninhamento_absurdo_e_rejeitado(void) {
    static char j[1024];
    size_t n = (size_t)snprintf(j, sizeof j,
        "{\"config_version\":7,\"coletor_id\":\"COL-TEST-01\",\"hub_id\":\"HUB-TEST-01\","
        "\"cliente_id\":\"CLI-000123\",\"site_id\":\"SITE-0001\",\"chave_futura\":");
    for (int i = 0; i < 200; i++) j[n++] = '[';
    j[n++] = '1';
    for (int i = 0; i < 200; i++) j[n++] = ']';
    n += (size_t)snprintf(j + n, sizeof j - n, ",\"canais\":[]}");

    config_t c;
    TEST_ASSERT_EQUAL_INT(-1, config_parse(j, n, &c));
}

/* A fronteira, dos dois lados. O esquema mais fundo que existe tem 5 niveis
 * (raiz -> canais -> canal -> map -> in), portanto 8 e folga e nao um limite
 * apertado a fingir de guarda. */
void test_aninhamento_no_limite_e_aceite(void) {
    static const char *j =
        "{\"config_version\":7,\"coletor_id\":\"COL-TEST-01\",\"hub_id\":\"HUB-TEST-01\","
        "\"cliente_id\":\"CLI-000123\",\"site_id\":\"SITE-0001\","
        "\"chave_futura\":[[[[[[[1]]]]]]],\"canais\":[]}"; /* raiz + 7 = 8 */
    config_t c;
    TEST_ASSERT_EQUAL_INT(0, parse(j, &c));
}

void test_aninhamento_um_acima_do_limite_e_rejeitado(void) {
    static const char *j =
        "{\"config_version\":7,\"coletor_id\":\"COL-TEST-01\",\"hub_id\":\"HUB-TEST-01\","
        "\"cliente_id\":\"CLI-000123\",\"site_id\":\"SITE-0001\","
        "\"chave_futura\":[[[[[[[[1]]]]]]]],\"canais\":[]}"; /* raiz + 8 = 9 */
    config_t c;
    TEST_ASSERT_EQUAL_INT(-1, parse(j, &c));
}

/*
 * `cert_ver` era a unica conversao de double para int sem gama no ficheiro, e
 * vai para uma COLUNA DA LINHA ASSINADA. Com 1e30 o UBSan acusa
 * "outside the range of representable values of type 'int'" e o resultado e
 * -2147483648 — um numero de certificado de calibracao que ninguem emitiu.
 */
void test_cert_ver_fora_da_gama_e_rejeitado(void) {
    static const char *j = ENVELOPE("7",
        "{\"ch\":1,\"sensor_id\":\"S1\",\"area_id\":\"A\","
        "\"tipo_medida\":\"temperatura\",\"unidade\":\"C\",\"protocolo_origem\":\"4-20ma\","
        "\"calibracao\":{\"cert_ver\":1e30,\"ganho\":1.0,\"offset\":0.0}}");
    config_t c;
    TEST_ASSERT_EQUAL_INT(-1, parse(j, &c));
}

/*
 * O `timezone_offset` entra no cabecalho canonico e o validador do servidor NAO
 * verifica formato nenhum: um "BANANAS" ali passa, e o dia inteiro fica selado
 * sem ancora de tempo. Para uma trilha de auditoria e o campo todo.
 */
void test_timezone_sem_forma_valida_e_rejeitado(void) {
    /*
     * Os modos de errar a forma, e nao so um. "-03:000" e o que faltava e o
     * unico que prova a verificacao de COMPRIMENTO: tem os seis primeiros
     * caracteres certos, portanto passa por todas as outras e so o
     * `strlen != 6` o apanha. Sem ele no conjunto, apagar essa linha deixava a
     * suite inteira verde.
     */
    static const char *MAUS[] = {"BANANAS", "-0X:00", "-03x00", "003:00", "-03:000"};
    for (size_t i = 0; i < sizeof MAUS / sizeof *MAUS; i++) {
        char j[256];
        snprintf(j, sizeof j,
                 "{\"config_version\":7,\"coletor_id\":\"COL-TEST-01\","
                 "\"hub_id\":\"HUB-TEST-01\",\"cliente_id\":\"CLI-000123\","
                 "\"site_id\":\"SITE-0001\",\"timezone_offset\":\"%s\",\"canais\":[]}",
                 MAUS[i]);
        config_t c;
        TEST_ASSERT_EQUAL_INT_MESSAGE(-1, config_parse(j, strlen(j), &c), MAUS[i]);
    }
}

void test_timezone_vazio_fica_no_default(void) {
    static const char *j =
        "{\"config_version\":7,\"coletor_id\":\"COL-TEST-01\",\"hub_id\":\"HUB-TEST-01\","
        "\"cliente_id\":\"CLI-000123\",\"site_id\":\"SITE-0001\","
        "\"timezone_offset\":\"\",\"canais\":[]}";
    config_t c;
    TEST_ASSERT_EQUAL_INT(0, parse(j, &c));
    TEST_ASSERT_EQUAL_STRING("-03:00", c.tz_offset);
}

/*
 * Um fuso BEM FORMADO que nao seja "-03:00" e recusado — e a recusa e o ponto.
 *
 * O campo entra no cabecalho ASSINADO mas nao chega ao relogio: o relogio.c tem
 * o fuso fixo em TZ_COLETOR e e de la que sai o offset de cada linha. Aceitar
 * "+05:30" produzia um ficheiro cujo cabecalho diz +05:30 e cujas 300 linhas
 * dizem todas -03:00, e como o validador do servidor e puramente criptografico
 * esse ficheiro VALIDA. Uma hora errada que valida e a pior coisa que uma
 * trilha de auditoria pode conter.
 *
 * Levantar esta recusa exige primeiro passar o fuso da config ao relogio.c.
 */
void test_timezone_bem_formado_mas_diferente_de_03_e_recusado(void) {
    static const char *j =
        "{\"config_version\":7,\"coletor_id\":\"COL-TEST-01\",\"hub_id\":\"HUB-TEST-01\","
        "\"cliente_id\":\"CLI-000123\",\"site_id\":\"SITE-0001\","
        "\"timezone_offset\":\"+05:30\",\"canais\":[]}";
    config_t c;
    TEST_ASSERT_EQUAL_INT(-1, parse(j, &c));
}

void test_timezone_03_explicito_e_aceite(void) {
    static const char *j =
        "{\"config_version\":7,\"coletor_id\":\"COL-TEST-01\",\"hub_id\":\"HUB-TEST-01\","
        "\"cliente_id\":\"CLI-000123\",\"site_id\":\"SITE-0001\","
        "\"timezone_offset\":\"-03:00\",\"canais\":[]}";
    config_t c;
    TEST_ASSERT_EQUAL_INT(0, parse(j, &c));
    TEST_ASSERT_EQUAL_STRING("-03:00", c.tz_offset);
}

/*
 * A FRONTEIRA do campo, e nao um valor absurdo. Com 79 caracteres o teste
 * passava mesmo com `>= max` trocado por `> max` — e sob esse mutante um id de
 * 48 e aceite e a copia escreve 49 bytes num char[48], entornando para dentro
 * do `hub_id`. O ASan nao ve isso: e dentro da mesma struct.
 */
static void id_de(char *dest, size_t n) {
    memset(dest, 'X', n);
    dest[n] = '\0';
}

void test_id_de_47_cabe_inteiro(void) {
    char longo[64], j[512];
    id_de(longo, 47);
    snprintf(j, sizeof j,
             "{\"config_version\":7,\"coletor_id\":\"%s\",\"hub_id\":\"HUB-TEST-01\","
             "\"cliente_id\":\"CLI-000123\",\"site_id\":\"SITE-0001\",\"canais\":[]}", longo);
    config_t c;
    TEST_ASSERT_EQUAL_INT(0, config_parse(j, strlen(j), &c));
    TEST_ASSERT_EQUAL_UINT(47, strlen(c.coletor_id));
    TEST_ASSERT_EQUAL_STRING("HUB-TEST-01", c.hub_id); /* nada entornou para aqui */
}

void test_id_de_48_e_rejeitado(void) {
    char longo[64], j[512];
    id_de(longo, 48);
    snprintf(j, sizeof j,
             "{\"config_version\":7,\"coletor_id\":\"%s\",\"hub_id\":\"HUB-TEST-01\","
             "\"cliente_id\":\"CLI-000123\",\"site_id\":\"SITE-0001\",\"canais\":[]}", longo);
    config_t c;
    TEST_ASSERT_EQUAL_INT(-1, config_parse(j, strlen(j), &c));
}

/* O contrato do header e do ARQUITETURA.md §5.1 por escrito: em erro, `saida`
 * fica ZERADO. Sem este teste, apagar o memset deixava a suite toda verde. */
void test_parse_falhado_zera_a_saida(void) {
    config_t c;
    TEST_ASSERT_EQUAL_INT(0, parse(J_CHEIO, &c));
    TEST_ASSERT_EQUAL_STRING("COL-TEST-01", c.coletor_id);

    TEST_ASSERT_EQUAL_INT(-1, config_parse("{", 1, &c));
    TEST_ASSERT_EQUAL_STRING("", c.coletor_id);
    TEST_ASSERT_EQUAL_STRING("", c.hub_id);
    TEST_ASSERT_EQUAL_STRING("", c.cliente_id);
    TEST_ASSERT_EQUAL_STRING("", c.site_id);
    TEST_ASSERT_EQUAL_UINT(0, c.n_canais);
    TEST_ASSERT_EQUAL_UINT(0, c.config_version);
}

/* 1e999 e infinito, nao um numero grande. Sela-se um coeficiente sem
 * significado e o ficheiro valida na mesma. */
void test_ganho_infinito_e_rejeitado(void) {
    static const char *j = ENVELOPE("7",
        "{\"ch\":1,\"sensor_id\":\"S1\",\"area_id\":\"A\","
        "\"tipo_medida\":\"temperatura\",\"unidade\":\"C\",\"protocolo_origem\":\"4-20ma\","
        "\"calibracao\":{\"cert_ver\":1,\"ganho\":1e999,\"offset\":0.0}}");
    config_t c;
    TEST_ASSERT_EQUAL_INT(-1, parse(j, &c));
}

/* Dois canais no mesmo `ch` sao duas leituras Modbus e duas linhas por ciclo
 * para uma so entrada fisica. */
void test_canal_repetido_e_rejeitado(void) {
    static const char *j = ENVELOPE("7",
        "{\"ch\":1,\"sensor_id\":\"S1\",\"area_id\":\"A\",\"tipo_medida\":\"temperatura\","
        "\"unidade\":\"C\",\"protocolo_origem\":\"4-20ma\"},"
        "{\"ch\":1,\"sensor_id\":\"S2\",\"area_id\":\"A\",\"tipo_medida\":\"temperatura\","
        "\"unidade\":\"C\",\"protocolo_origem\":\"4-20ma\"}");
    config_t c;
    TEST_ASSERT_EQUAL_INT(-1, parse(j, &c));
}

/* Os quatro ids formam o NOME DO FICHEIRO no cartao e o caminho no servidor —
 * as mesmas regras do validar_segmento_path do contrato/formato.py. */
void test_coletor_id_ponto_ponto_e_rejeitado(void) {
    static const char *j =
        "{\"config_version\":7,\"coletor_id\":\"..\",\"hub_id\":\"HUB-TEST-01\","
        "\"cliente_id\":\"CLI-000123\",\"site_id\":\"SITE-0001\",\"canais\":[]}";
    config_t c;
    TEST_ASSERT_EQUAL_INT(-1, parse(j, &c));
}

void test_hub_id_com_barra_e_rejeitado(void) {
    static const char *j =
        "{\"config_version\":7,\"coletor_id\":\"COL-TEST-01\","
        "\"hub_id\":\"HUB/../etc\",\"cliente_id\":\"CLI-000123\","
        "\"site_id\":\"SITE-0001\",\"canais\":[]}";
    config_t c;
    TEST_ASSERT_EQUAL_INT(-1, parse(j, &c));
}

void test_site_id_vazio_e_rejeitado(void) {
    static const char *j =
        "{\"config_version\":7,\"coletor_id\":\"COL-TEST-01\","
        "\"hub_id\":\"HUB-TEST-01\",\"cliente_id\":\"CLI-000123\","
        "\"site_id\":\"\",\"canais\":[]}";
    config_t c;
    TEST_ASSERT_EQUAL_INT(-1, parse(j, &c));
}

void test_id_maior_que_o_campo_e_rejeitado_sem_truncar(void) {
    char j[512];
    char longo[80];
    memset(longo, 'X', sizeof longo - 1);
    longo[sizeof longo - 1] = '\0';
    snprintf(j, sizeof j,
             "{\"config_version\":7,\"coletor_id\":\"%s\",\"hub_id\":\"HUB-TEST-01\","
             "\"cliente_id\":\"CLI-000123\",\"site_id\":\"SITE-0001\",\"canais\":[]}",
             longo);
    config_t c;
    TEST_ASSERT_EQUAL_INT(-1, config_parse(j, strlen(j), &c));
}

/* --- regra de versao e nao-substituicao ---------------------------------- */

void test_versao_maior_e_aplicada(void) {
    config_t vigente;
    config_padrao_rdc15(&vigente);
    TEST_ASSERT_EQUAL_INT(0, config_aplicar(&vigente, J_CHEIO, strlen(J_CHEIO), REF));
    TEST_ASSERT_EQUAL_UINT(7, vigente.config_version);
    TEST_ASSERT_EQUAL_STRING("COL-TEST-01", vigente.coletor_id);
}

void test_versao_igual_e_ignorada_e_nao_mexe_na_vigente(void) {
    config_t vigente;
    config_padrao_rdc15(&vigente);
    TEST_ASSERT_EQUAL_INT(0, config_aplicar(&vigente, J_CHEIO, strlen(J_CHEIO), REF));

    static const char *igual = ENVELOPE("7",
        "{\"ch\":9,\"sensor_id\":\"SNR-OUTRO\",\"area_id\":\"A\","
        "\"tipo_medida\":\"temperatura\",\"unidade\":\"C\","
        "\"protocolo_origem\":\"4-20ma\"}");
    TEST_ASSERT_EQUAL_INT(-2, config_aplicar(&vigente, igual, strlen(igual), REF));
    TEST_ASSERT_EQUAL_UINT(7, vigente.config_version);
    TEST_ASSERT_EQUAL_STRING("SNR-EXP-TEMP-01", vigente.canais[0].sensor_id);
}

void test_versao_menor_e_ignorada(void) {
    config_t vigente;
    config_padrao_rdc15(&vigente);
    TEST_ASSERT_EQUAL_INT(0, config_aplicar(&vigente, J_CHEIO, strlen(J_CHEIO), REF));

    static const char *velha = ENVELOPE("6", CANAL_CHEIO);
    TEST_ASSERT_EQUAL_INT(-2, config_aplicar(&vigente, velha, strlen(velha), REF));
    TEST_ASSERT_EQUAL_UINT(7, vigente.config_version);
}

/* O que interessa nao e o -1: e a vigente continuar inteira depois dele. */
void test_config_ma_nao_substitui_a_vigente(void) {
    config_t vigente;
    config_padrao_rdc15(&vigente);
    TEST_ASSERT_EQUAL_INT(0, config_aplicar(&vigente, J_CHEIO, strlen(J_CHEIO), REF));

    static const char *forjada = ENVELOPE("9",
        "{\"ch\":1,\"sensor_id\":\"S1\\n# hub_id: OUTRO\",\"area_id\":\"A\","
        "\"tipo_medida\":\"temperatura\",\"unidade\":\"C\","
        "\"protocolo_origem\":\"4-20ma\"}");
    TEST_ASSERT_EQUAL_INT(-1, config_aplicar(&vigente, forjada, strlen(forjada), REF));

    TEST_ASSERT_EQUAL_UINT(7, vigente.config_version);
    TEST_ASSERT_EQUAL_STRING("COL-TEST-01", vigente.coletor_id);
    TEST_ASSERT_EQUAL_UINT(1, vigente.n_canais);
    TEST_ASSERT_EQUAL_STRING("SNR-EXP-TEMP-01", vigente.canais[0].sensor_id);
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 18.0, vigente.canais[0].limite_min);
}

void test_lixo_nao_substitui_a_vigente(void) {
    config_t vigente;
    config_padrao_rdc15(&vigente);
    TEST_ASSERT_EQUAL_INT(0, config_aplicar(&vigente, J_CHEIO, strlen(J_CHEIO), REF));
    TEST_ASSERT_EQUAL_INT(-1, config_aplicar(&vigente, "{", 1, REF));
    TEST_ASSERT_EQUAL_UINT(7, vigente.config_version);
    TEST_ASSERT_EQUAL_STRING("COL-TEST-01", vigente.coletor_id);
}

/* --- os DOIS coletor_id --------------------------------------------------- */

/*
 * O `coletor_id` do bootstrap decide o topico em que a config chega; o que vem
 * dentro dela decide o nome do ficheiro no cartao e o cabecalho ASSINADO. Nada
 * os comparava, e a discordancia so aparecia quando um auditor punha o ficheiro
 * ao lado do broker.
 */
void test_config_de_outro_coletor_e_recusada(void) {
    config_t vigente;
    config_padrao_rdc15(&vigente);
    TEST_ASSERT_EQUAL_INT(CONFIG_ERRO_OUTRO_COLETOR,
                          config_aplicar(&vigente, J_CHEIO, strlen(J_CHEIO), "COL-OUTRO"));
    /* O que interessa nao e o -3: e a vigente nao ter ficado com a identidade
     * do outro coletor. */
    TEST_ASSERT_EQUAL_STRING("", vigente.coletor_id);
    TEST_ASSERT_EQUAL_UINT(0, vigente.config_version);
}

/* Uma config de outro coletor com versao ALTA nao pode sequer competir: a
 * comparacao de id corre antes da regra de versao. */
void test_coletor_errado_com_versao_alta_nao_derruba_a_boa(void) {
    config_t vigente;
    config_padrao_rdc15(&vigente);
    TEST_ASSERT_EQUAL_INT(0, config_aplicar(&vigente, J_CHEIO, strlen(J_CHEIO), REF));

    static const char *alheia =
        "{\"config_version\":99,\"coletor_id\":\"COL-VIZINHO\","
        "\"hub_id\":\"HUB-TEST-01\",\"cliente_id\":\"CLI-000123\","
        "\"site_id\":\"SITE-0001\"}";
    TEST_ASSERT_EQUAL_INT(CONFIG_ERRO_OUTRO_COLETOR,
                          config_aplicar(&vigente, alheia, strlen(alheia), REF));
    TEST_ASSERT_EQUAL_UINT(7, vigente.config_version);
    TEST_ASSERT_EQUAL_STRING("COL-TEST-01", vigente.coletor_id);
}

/* Sem referencia nao ha como saber se a config e para este aparelho, e o lado
 * seguro dessa duvida e nao aceitar. */
void test_sem_referencia_nao_se_aplica_nada(void) {
    config_t vigente;
    config_padrao_rdc15(&vigente);
    TEST_ASSERT_EQUAL_INT(CONFIG_ERRO_OUTRO_COLETOR,
                          config_aplicar(&vigente, J_CHEIO, strlen(J_CHEIO), NULL));
    TEST_ASSERT_EQUAL_INT(CONFIG_ERRO_OUTRO_COLETOR,
                          config_aplicar(&vigente, J_CHEIO, strlen(J_CHEIO), ""));
    TEST_ASSERT_EQUAL_STRING("", vigente.coletor_id);
}

/* --- fallback regulatorio ------------------------------------------------- */

void test_fallback_regulatorio_tem_limiares(void) {
    config_t c;
    config_padrao_rdc15(&c);
    TEST_ASSERT_EQUAL_UINT(0, c.config_version);
    TEST_ASSERT_EQUAL_UINT(60, c.intervalo_leitura_s);
    TEST_ASSERT_EQUAL_UINT(3, c.alarme_n);
    TEST_ASSERT_DOUBLE_WITHIN(1e-12, 0.0, c.alarme_margem);
    TEST_ASSERT_TRUE(c.n_canais > 0);
    for (size_t i = 0; i < c.n_canais; i++) {
        TEST_ASSERT_TRUE_MESSAGE(c.canais[i].tem_min || c.canais[i].tem_max,
                                 "canal do fallback sem limiar nenhum");
    }
    TEST_ASSERT_TRUE(c.canais[0].tem_min);
    TEST_ASSERT_TRUE(c.canais[0].tem_max);
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 18.0, c.canais[0].limite_min);
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 22.0, c.canais[0].limite_max);
}

/* Sem cadastro nao ha identidade — e sem identidade nao se sela ficheiro
 * nenhum. O fallback serve para VIGIAR, nao para assinar prova. */
void test_fallback_nao_inventa_identidade(void) {
    config_t c;
    config_padrao_rdc15(&c);
    TEST_ASSERT_EQUAL_STRING("", c.coletor_id);
    TEST_ASSERT_EQUAL_STRING("", c.hub_id);
    TEST_ASSERT_EQUAL_STRING("", c.cliente_id);
    TEST_ASSERT_EQUAL_STRING("", c.site_id);
    TEST_ASSERT_EQUAL_INT(0, config_identidade_completa(&c));
}

void test_config_do_cadastro_tem_identidade_completa(void) {
    config_t c;
    TEST_ASSERT_EQUAL_INT(0, parse(J_CHEIO, &c));
    TEST_ASSERT_EQUAL_INT(1, config_identidade_completa(&c));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_parse_de_config_completa);
    RUN_TEST(test_payload_sem_terminador_respeita_o_comprimento);
    RUN_TEST(test_map_ausente_desliga_a_escala);
    RUN_TEST(test_faixa_ausente_desliga_o_gate);
    RUN_TEST(test_filtro_ausente_da_alpha_zero);
    RUN_TEST(test_calibracao_ausente_e_neutra);
    RUN_TEST(test_limites_ausentes_nao_criam_limiar);
    RUN_TEST(test_limite_so_de_um_lado);
    RUN_TEST(test_area_id_nulo_fica_vazio);
    RUN_TEST(test_tipo_medida_nulo_fica_vazio);
    RUN_TEST(test_registro_e_ignorado_e_nao_rejeita);
    RUN_TEST(test_json_invalido_e_rejeitado);
    RUN_TEST(test_sem_config_version_e_rejeitado);
    RUN_TEST(test_dezassete_canais_sao_rejeitados);
    RUN_TEST(test_dezasseis_canais_passam);
    RUN_TEST(test_dezasseis_canais_no_maximo_cabem_no_tecto);
    RUN_TEST(test_payload_acima_do_tecto_e_rejeitado);
    RUN_TEST(test_quebra_de_linha_num_campo_e_rejeitada);
    RUN_TEST(test_retorno_de_carro_no_timezone_e_rejeitado);
    RUN_TEST(test_barra_vertical_num_campo_e_rejeitada);
    RUN_TEST(test_topo_que_nao_e_objecto_e_rejeitado);
    RUN_TEST(test_config_version_como_texto_e_rejeitada);
    RUN_TEST(test_config_version_negativa_e_rejeitada);
    RUN_TEST(test_texto_que_nao_e_texto_e_rejeitado);
    RUN_TEST(test_numero_que_nao_e_numero_e_rejeitado);
    RUN_TEST(test_intervalo_zero_e_rejeitado);
    RUN_TEST(test_alarme_n_zero_e_rejeitado);
    RUN_TEST(test_canal_sem_sensor_id_e_rejeitado);
    RUN_TEST(test_canal_zero_e_rejeitado);
    RUN_TEST(test_map_com_tres_valores_e_rejeitado);
    RUN_TEST(test_alpha_fora_da_gama_e_rejeitado);
    RUN_TEST(test_aninhamento_absurdo_e_rejeitado);
    RUN_TEST(test_aninhamento_no_limite_e_aceite);
    RUN_TEST(test_aninhamento_um_acima_do_limite_e_rejeitado);
    RUN_TEST(test_cert_ver_fora_da_gama_e_rejeitado);
    RUN_TEST(test_timezone_sem_forma_valida_e_rejeitado);
    RUN_TEST(test_timezone_vazio_fica_no_default);
    RUN_TEST(test_timezone_bem_formado_mas_diferente_de_03_e_recusado);
    RUN_TEST(test_timezone_03_explicito_e_aceite);
    RUN_TEST(test_id_de_47_cabe_inteiro);
    RUN_TEST(test_id_de_48_e_rejeitado);
    RUN_TEST(test_parse_falhado_zera_a_saida);
    RUN_TEST(test_ganho_infinito_e_rejeitado);
    RUN_TEST(test_canal_repetido_e_rejeitado);
    RUN_TEST(test_coletor_id_ponto_ponto_e_rejeitado);
    RUN_TEST(test_hub_id_com_barra_e_rejeitado);
    RUN_TEST(test_site_id_vazio_e_rejeitado);
    RUN_TEST(test_id_maior_que_o_campo_e_rejeitado_sem_truncar);
    RUN_TEST(test_versao_maior_e_aplicada);
    RUN_TEST(test_versao_igual_e_ignorada_e_nao_mexe_na_vigente);
    RUN_TEST(test_versao_menor_e_ignorada);
    RUN_TEST(test_config_ma_nao_substitui_a_vigente);
    RUN_TEST(test_lixo_nao_substitui_a_vigente);
    RUN_TEST(test_config_de_outro_coletor_e_recusada);
    RUN_TEST(test_coletor_errado_com_versao_alta_nao_derruba_a_boa);
    RUN_TEST(test_sem_referencia_nao_se_aplica_nada);
    RUN_TEST(test_fallback_regulatorio_tem_limiares);
    RUN_TEST(test_fallback_nao_inventa_identidade);
    RUN_TEST(test_config_do_cadastro_tem_identidade_completa);
    return UNITY_END();
}
