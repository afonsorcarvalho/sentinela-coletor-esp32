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
    return UNITY_END();
}
