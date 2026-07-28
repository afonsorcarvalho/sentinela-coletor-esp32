#include <stdio.h>
#include <string.h>
#include <unity.h>

#include "ui/ui_historico_dados.h"

void setUp(void) { ui_hist_limpar(); }
void tearDown(void) {}

void test_abrir_cria_episodio_em_curso(void) {
    ui_hist_abrir("CAM-01", "acima", "28/07", "14:03:07", 1000);

    TEST_ASSERT_EQUAL_UINT(1, ui_hist_guardados());
    TEST_ASSERT_EQUAL_UINT(1, ui_hist_total());

    const ui_episodio_t *e = ui_hist_ver(0);
    TEST_ASSERT_NOT_NULL(e);
    TEST_ASSERT_EQUAL_STRING("CAM-01", e->sensor_id);
    TEST_ASSERT_EQUAL_STRING("MAX", e->limite);
    TEST_ASSERT_EQUAL_STRING("28/07", e->dia_entrada);
    TEST_ASSERT_EQUAL_STRING("14:03:07", e->hora_entrada);
    /* Em curso: sem hora de saida. */
    TEST_ASSERT_EQUAL_STRING("", e->hora_saida);
}

/* A esteira chama mostrar a CADA SEGUNDO, nao so na transicao. Sem esta
 * guarda, um alarme de 20 minutos criava 1200 episodios. */
void test_abrir_repetido_nao_duplica(void) {
    ui_hist_abrir("CAM-01", "acima", "28/07", "14:03:07", 1000);
    ui_hist_abrir("CAM-01", "acima", "28/07", "14:03:08", 2000);
    ui_hist_abrir("CAM-01", "acima", "28/07", "14:03:09", 3000);

    TEST_ASSERT_EQUAL_UINT(1, ui_hist_guardados());
    TEST_ASSERT_EQUAL_UINT(1, ui_hist_total());
    /* A hora de entrada e a da PRIMEIRA, nao a da ultima. */
    TEST_ASSERT_EQUAL_STRING("14:03:07", ui_hist_ver(0)->hora_entrada);
}

void test_abaixo_vira_min(void) {
    ui_hist_abrir("CAM-03", "abaixo", "28/07", "09:12:00", 1000);
    TEST_ASSERT_EQUAL_STRING("MIN", ui_hist_ver(0)->limite);
}

/* Violacao desconhecida nao pode virar MAX por defeito: um alarme de minimo
 * mostrado como maximo manda o tecnico ao sitio errado. */
void test_violacao_desconhecida_fica_marcada(void) {
    ui_hist_abrir("CAM-04", "sei-la", "28/07", "09:12:00", 1000);
    TEST_ASSERT_EQUAL_STRING("?", ui_hist_ver(0)->limite);
}

void test_fechar_carimba_a_saida(void) {
    ui_hist_abrir("CAM-01", "acima", "28/07", "14:03:07", 1000);
    ui_hist_fechar("CAM-01", "14:21:30", 1081000);

    const ui_episodio_t *e = ui_hist_ver(0);
    TEST_ASSERT_EQUAL_STRING("14:21:30", e->hora_saida);
    TEST_ASSERT_EQUAL_UINT32(1081000, e->saida_ms);
    /* Nao criou episodio novo. */
    TEST_ASSERT_EQUAL_UINT(1, ui_hist_guardados());
}

/* A esteira tambem chama esconder a cada segundo quando NAO ha alarme. */
void test_fechar_sem_episodio_aberto_nao_faz_nada(void) {
    ui_hist_fechar("CAM-09", "14:21:30", 1081000);
    TEST_ASSERT_EQUAL_UINT(0, ui_hist_guardados());
    TEST_ASSERT_EQUAL_UINT(0, ui_hist_total());
}

void test_fechar_duas_vezes_nao_mexe_na_segunda(void) {
    ui_hist_abrir("CAM-01", "acima", "28/07", "14:03:07", 1000);
    ui_hist_fechar("CAM-01", "14:21:30", 1081000);
    ui_hist_fechar("CAM-01", "15:00:00", 4000000);

    TEST_ASSERT_EQUAL_STRING("14:21:30", ui_hist_ver(0)->hora_saida);
}

/* Fechado e reaberto e um episodio NOVO, nao a continuacao do anterior. */
void test_reabrir_depois_de_fechar_cria_novo(void) {
    ui_hist_abrir("CAM-01", "acima", "28/07", "14:03:07", 1000);
    ui_hist_fechar("CAM-01", "14:21:30", 1081000);
    ui_hist_abrir("CAM-01", "abaixo", "28/07", "16:00:00", 8000000);

    TEST_ASSERT_EQUAL_UINT(2, ui_hist_guardados());
    TEST_ASSERT_EQUAL_UINT(2, ui_hist_total());
    /* O mais recente vem primeiro. */
    TEST_ASSERT_EQUAL_STRING("16:00:00", ui_hist_ver(0)->hora_entrada);
    TEST_ASSERT_EQUAL_STRING("MIN", ui_hist_ver(0)->limite);
    TEST_ASSERT_EQUAL_STRING("14:03:07", ui_hist_ver(1)->hora_entrada);
}

/* Dois sensores em alarme ao mesmo tempo tem de ter episodios independentes. */
void test_dois_sensores_em_simultaneo(void) {
    ui_hist_abrir("CAM-01", "acima", "28/07", "14:03:07", 1000);
    ui_hist_abrir("AMB-02", "abaixo", "28/07", "14:05:00", 120000);
    ui_hist_fechar("CAM-01", "14:21:30", 1081000);

    TEST_ASSERT_EQUAL_UINT(2, ui_hist_guardados());
    /* O AMB-02 e o mais recente e continua em curso. */
    TEST_ASSERT_EQUAL_STRING("AMB-02", ui_hist_ver(0)->sensor_id);
    TEST_ASSERT_EQUAL_STRING("", ui_hist_ver(0)->hora_saida);
    TEST_ASSERT_EQUAL_STRING("CAM-01", ui_hist_ver(1)->sensor_id);
    TEST_ASSERT_EQUAL_STRING("14:21:30", ui_hist_ver(1)->hora_saida);
}

/* O millis() da a volta aos 49,7 dias. A subtraccao uint32_t trata isso
 * sozinha: e definida modulo 2^32, portanto atravessar a volta da o tempo
 * verdadeiro. Um guard "se fim < entrada entao zero" parece defensivo e e o
 * contrario — transforma a resposta certa em "< 1 min". */
void test_duracao_atravessa_a_volta_do_relogio(void) {
    char buf[16];
    ui_hist_abrir("CAM-01", "acima", "28/07", "23:58:00", 0xFFFF0000U);
    ui_hist_fechar("CAM-01", "00:00:06", 0x0000F000U);

    ui_hist_duracao(ui_hist_ver(0), 0, buf, sizeof buf);
    TEST_ASSERT_EQUAL_STRING("2 min", buf);
}

void test_reconhecer_carimba_o_episodio_aberto(void) {
    ui_hist_abrir("CAM-01", "acima", "28/07", "14:03:07", 1000);
    ui_hist_reconhecer("CAM-01", "14:05:00");

    TEST_ASSERT_EQUAL_STRING("14:05:00", ui_hist_ver(0)->hora_reconhecido);
}

/* Reconhecer depois de o alarme sair e o caso normal: o tecnico chega tarde. */
void test_reconhecer_sem_aberto_apanha_o_ultimo_fechado(void) {
    ui_hist_abrir("CAM-01", "acima", "28/07", "10:00:00", 1000);
    ui_hist_fechar("CAM-01", "10:10:00", 601000);
    ui_hist_abrir("CAM-01", "acima", "28/07", "14:03:07", 20000000);
    ui_hist_fechar("CAM-01", "14:21:30", 21100000);

    ui_hist_reconhecer("CAM-01", "14:25:00");

    /* O mais recente, nao o primeiro. */
    TEST_ASSERT_EQUAL_STRING("14:25:00", ui_hist_ver(0)->hora_reconhecido);
    TEST_ASSERT_EQUAL_STRING("", ui_hist_ver(1)->hora_reconhecido);
}

void test_reconhecer_sensor_desconhecido_nao_faz_nada(void) {
    ui_hist_abrir("CAM-01", "acima", "28/07", "14:03:07", 1000);
    ui_hist_reconhecer("AMB-09", "14:05:00");

    TEST_ASSERT_EQUAL_STRING("", ui_hist_ver(0)->hora_reconhecido);
    TEST_ASSERT_EQUAL_UINT(1, ui_hist_guardados());
}

/*
 * Fechar sem hora nao pode deixar o episodio a ler como aberto: "" e o
 * sentinela do "em curso", e um zombie desses bloqueia o sensor para sempre —
 * a guarda de idempotencia ve-o como aberto e nunca mais deixa entrar um
 * episodio novo daquele sensor.
 *
 * O modulo ACEITA hora vazia e NULL (ha um ramo explicito para isso), portanto
 * tem de provar o que faz ao aceitar. Sem este teste, a garantia fica
 * pendurada numa promessa do ui_relogio_hora(), que so nasce na Task 5: se
 * alguma vez ele devolver NULL numa falha de RTC, nada na suite se queixa e o
 * zombie volta.
 *
 * Afirma o INVARIANTE, nao o literal: o dia em que alguem preferir "?" a
 * "--:--:--" o teste nao pode partir por causa disso.
 */
void test_fechar_com_hora_vazia_fecha_mesmo_assim(void) {
    ui_hist_abrir("CAM-01", "acima", "28/07", "14:03:07", 1000);
    ui_hist_fechar("CAM-01", "", 61000);
    TEST_ASSERT_NOT_EQUAL(0, ui_hist_ver(0)->hora_saida[0]);
    /* E o sensor tem de conseguir alarmar outra vez. */
    ui_hist_abrir("CAM-01", "acima", "28/07", "15:00:00", 4000000);
    TEST_ASSERT_EQUAL_UINT(2, ui_hist_guardados());
}

/*
 * Espelho do teste acima, para o reconhecimento: "" e o sentinela de "ninguem
 * reconheceu", portanto carimbar sem relogio nao pode deixar o episodio a ler
 * como por reconhecer — a tela mostrava "--" para um alarme que alguem
 * respondeu, e a resposta desaparecia sem sinal nenhum.
 *
 * Invariante, nao literal: quem preferir "?" a "--:--:--" nao parte isto.
 */
void test_reconhecer_sem_hora_continua_a_contar_como_reconhecido(void) {
    ui_hist_abrir("CAM-01", "acima", "28/07", "14:03:07", 1000);
    ui_hist_reconhecer("CAM-01", "");
    TEST_ASSERT_NOT_EQUAL(0, ui_hist_ver(0)->hora_reconhecido[0]);

    ui_hist_abrir("AMB-02", "acima", "28/07", "14:04:00", 2000);
    ui_hist_reconhecer("AMB-02", NULL);
    TEST_ASSERT_NOT_EQUAL(0, ui_hist_ver(0)->hora_reconhecido[0]);
}

/* Entrada sem relogio tem de ficar MARCADA, nao vazia: uma celula em branco na
 * tela le-se como "nao ha hora", e o que aconteceu foi "houve alarme e nao
 * havia relogio". Dois testes porque a guarda tem dois modos de falhar. */
void test_abrir_com_dia_e_hora_vazios_marca_a_entrada(void) {
    ui_hist_abrir("CAM-01", "acima", "", "", 1000);
    TEST_ASSERT_NOT_EQUAL(0, ui_hist_ver(0)->dia_entrada[0]);
    TEST_ASSERT_NOT_EQUAL(0, ui_hist_ver(0)->hora_entrada[0]);
}

void test_abrir_com_dia_e_hora_nulos_marca_a_entrada(void) {
    ui_hist_abrir("CAM-01", "acima", NULL, NULL, 1000);
    TEST_ASSERT_NOT_EQUAL(0, ui_hist_ver(0)->dia_entrada[0]);
    TEST_ASSERT_NOT_EQUAL(0, ui_hist_ver(0)->hora_entrada[0]);
}

/* Com um aberto e um fechado do mesmo sensor, ganha o aberto — e o que esta a
 * acontecer agora, e e esse que o tecnico esta a ver na esteira. */
void test_reconhecer_prefere_o_aberto_ao_fechado(void) {
    ui_hist_abrir("CAM-01", "acima", "28/07", "10:00:00", 1000);
    ui_hist_fechar("CAM-01", "10:10:00", 601000);
    ui_hist_abrir("CAM-01", "acima", "28/07", "14:03:07", 20000000);

    ui_hist_reconhecer("CAM-01", "14:05:00");

    TEST_ASSERT_EQUAL_STRING("14:05:00", ui_hist_ver(0)->hora_reconhecido);
    TEST_ASSERT_EQUAL_STRING("", ui_hist_ver(1)->hora_reconhecido);
}

/* O anel guarda 50 e a contagem total conta todos. E essa diferenca que
 * permite ao rodape dizer "50 de 137" em vez de calar o que descartou. */
void test_anel_cheio_guarda_os_ultimos_e_conta_todos(void) {
    char id[UI_HIST_ID];
    for (unsigned i = 0; i < 60; i++) {
        snprintf(id, sizeof id, "S-%02u", i);
        ui_hist_abrir(id, "acima", "28/07", "10:00:00", 1000 * (i + 1));
        ui_hist_fechar(id, "10:01:00", 1000 * (i + 1) + 60000);
    }

    TEST_ASSERT_EQUAL_UINT(UI_HIST_ALARMES, ui_hist_guardados());
    TEST_ASSERT_EQUAL_UINT(60, ui_hist_total());

    /* O mais recente e o ultimo que entrou. */
    TEST_ASSERT_EQUAL_STRING("S-59", ui_hist_ver(0)->sensor_id);
    /* O mais antigo ainda guardado e o 60-50 = 10. */
    TEST_ASSERT_EQUAL_STRING("S-10", ui_hist_ver(UI_HIST_ALARMES - 1)->sensor_id);
    /* Nao ha um 51.o. */
    TEST_ASSERT_NULL(ui_hist_ver(UI_HIST_ALARMES));
}

void test_ver_fora_do_alcance_devolve_nulo(void) {
    TEST_ASSERT_NULL(ui_hist_ver(0));
    ui_hist_abrir("CAM-01", "acima", "28/07", "14:03:07", 1000);
    TEST_ASSERT_NOT_NULL(ui_hist_ver(0));
    TEST_ASSERT_NULL(ui_hist_ver(1));
}

void test_limpar_zera_tudo_incluindo_o_total(void) {
    ui_hist_abrir("CAM-01", "acima", "28/07", "14:03:07", 1000);
    ui_hist_limpar();

    TEST_ASSERT_EQUAL_UINT(0, ui_hist_guardados());
    TEST_ASSERT_EQUAL_UINT(0, ui_hist_total());
    TEST_ASSERT_NULL(ui_hist_ver(0));
}

void test_duracao_de_episodio_fechado(void) {
    char buf[16];
    ui_hist_abrir("CAM-01", "acima", "28/07", "14:03:00", 0);
    ui_hist_fechar("CAM-01", "14:21:00", 18U * 60U * 1000U);

    ui_hist_duracao(ui_hist_ver(0), 0, buf, sizeof buf);
    TEST_ASSERT_EQUAL_STRING("18 min", buf);
}

/* Em curso conta ate agora, nao ate um saida_ms que ainda nao existe. */
void test_duracao_em_curso_conta_ate_agora(void) {
    char buf[16];
    ui_hist_abrir("AMB-02", "acima", "28/07", "08:55:00", 1000);

    ui_hist_duracao(ui_hist_ver(0), 1000 + 12U * 60U * 1000U, buf, sizeof buf);
    TEST_ASSERT_EQUAL_STRING("12 min", buf);
}

/* Menos de um minuto nao pode ser "0 min": um alarme que existiu nao pode
 * mostrar-se como se nao tivesse durado nada. */
void test_duracao_abaixo_de_um_minuto(void) {
    char buf[16];
    ui_hist_abrir("CAM-01", "acima", "28/07", "14:03:00", 0);
    ui_hist_fechar("CAM-01", "14:03:30", 30000);

    ui_hist_duracao(ui_hist_ver(0), 0, buf, sizeof buf);
    TEST_ASSERT_EQUAL_STRING("< 1 min", buf);
}

void test_duracao_passa_a_horas(void) {
    char buf[16];
    ui_hist_abrir("CAM-01", "acima", "28/07", "10:00:00", 0);
    ui_hist_fechar("CAM-01", "12:05:00", 125U * 60U * 1000U);

    ui_hist_duracao(ui_hist_ver(0), 0, buf, sizeof buf);
    TEST_ASSERT_EQUAL_STRING("2 h 05", buf);
}

/* Episodio nulo tem de deixar o buffer VAZIO, nao intacto: quem chama passa o
 * resultado directo ao lv_table, e uma pilha por inicializar seria desenhada
 * como texto ate ao primeiro NUL. */
void test_duracao_de_nulo_esvazia_o_buffer(void) {
    char buf[16] = "lixo";
    ui_hist_duracao(NULL, 0, buf, sizeof buf);
    TEST_ASSERT_EQUAL_STRING("", buf);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_abrir_cria_episodio_em_curso);
    RUN_TEST(test_abrir_repetido_nao_duplica);
    RUN_TEST(test_abaixo_vira_min);
    RUN_TEST(test_violacao_desconhecida_fica_marcada);
    RUN_TEST(test_fechar_carimba_a_saida);
    RUN_TEST(test_fechar_sem_episodio_aberto_nao_faz_nada);
    RUN_TEST(test_fechar_duas_vezes_nao_mexe_na_segunda);
    RUN_TEST(test_reabrir_depois_de_fechar_cria_novo);
    RUN_TEST(test_dois_sensores_em_simultaneo);
    RUN_TEST(test_duracao_atravessa_a_volta_do_relogio);
    RUN_TEST(test_reconhecer_carimba_o_episodio_aberto);
    RUN_TEST(test_reconhecer_sem_aberto_apanha_o_ultimo_fechado);
    RUN_TEST(test_reconhecer_sensor_desconhecido_nao_faz_nada);
    RUN_TEST(test_reconhecer_prefere_o_aberto_ao_fechado);
    RUN_TEST(test_fechar_com_hora_vazia_fecha_mesmo_assim);
    RUN_TEST(test_reconhecer_sem_hora_continua_a_contar_como_reconhecido);
    RUN_TEST(test_abrir_com_dia_e_hora_vazios_marca_a_entrada);
    RUN_TEST(test_abrir_com_dia_e_hora_nulos_marca_a_entrada);
    RUN_TEST(test_anel_cheio_guarda_os_ultimos_e_conta_todos);
    RUN_TEST(test_ver_fora_do_alcance_devolve_nulo);
    RUN_TEST(test_limpar_zera_tudo_incluindo_o_total);
    RUN_TEST(test_duracao_de_episodio_fechado);
    RUN_TEST(test_duracao_em_curso_conta_ate_agora);
    RUN_TEST(test_duracao_abaixo_de_um_minuto);
    RUN_TEST(test_duracao_passa_a_horas);
    RUN_TEST(test_duracao_de_nulo_esvazia_o_buffer);
    return UNITY_END();
}
