#include <string.h>
#include <unity.h>

#include "app/motivo_reset.h"

void setUp(void) {}
void tearDown(void) {}

/*
 * Os numeros sao os do esp_reset_reason_t (esp_system.h) e estao aqui EM CRU de
 * proposito. O modulo nao inclui o header do IDF — se incluisse nao rodava no
 * host — portanto a unica coisa que amarra o nome ao valor certo e esta tabela.
 * Se um dia o IDF renumerar o enum, e este teste que tem de ser reescrito a mao,
 * e e por isso que ele repete os numeros em vez de os importar.
 */

/* O motivo que da nome a esta tarefa. Depois de um reinicio pelo watchdog, o
 * cartao tem de dizer TASK_WDT — foi a falta exata disto que fez o congelamento
 * de 2026-08-02 custar um dia de inferencia. */
void test_task_wdt_tem_nome_proprio(void) {
    TEST_ASSERT_EQUAL_STRING("TASK_WDT", motivo_reset_nome(6));
}

/* TASK_WDT (6) e INT_WDT (5) sao vizinhos no enum e contam historias
 * diferentes: um e uma tarefa que deixou de alimentar o cao, o outro e uma
 * interrupcao presa. Troca-los faz o proximo diagnostico procurar no lugar
 * errado. */
void test_os_dois_watchdogs_nao_se_confundem(void) {
    TEST_ASSERT_EQUAL_STRING("INT_WDT", motivo_reset_nome(5));
    TEST_ASSERT_EQUAL_STRING("WDT", motivo_reset_nome(7));
}

/* O caso normal, e o unico que as 56 linhas antigas do arranques.txt sabiam
 * contar. Tem de continuar a distinguir-se de um panico. */
void test_poweron_e_panico_nao_se_confundem(void) {
    TEST_ASSERT_EQUAL_STRING("POWERON", motivo_reset_nome(1));
    TEST_ASSERT_EQUAL_STRING("PANIC", motivo_reset_nome(4));
    TEST_ASSERT_EQUAL_STRING("SW", motivo_reset_nome(3));
    TEST_ASSERT_EQUAL_STRING("BROWNOUT", motivo_reset_nome(9));
}

/*
 * O guard. Um motivo que o IDF acrescente amanha cai aqui, e a alternativa a
 * este ramo e devolver NULL — que o snprintf do chamador imprimiria como
 * "(null)" no melhor dos casos e rebentaria no pior, num caminho de arranque
 * que corre ANTES de haver qualquer log a funcionar no cartao.
 *
 * Nunca NULL, nunca vazio: quem le o cartao fica com "?(37)" e ainda assim tem
 * o numero para ir ao esp_system.h.
 */
void test_motivo_desconhecido_nao_devolve_nulo(void) {
    const int FORA[] = {-1, 16, 37, 255, 1000};
    for (unsigned i = 0; i < sizeof FORA / sizeof FORA[0]; i++) {
        const char *n = motivo_reset_nome(FORA[i]);
        TEST_ASSERT_NOT_NULL(n);
        TEST_ASSERT_TRUE_MESSAGE(n[0] != '\0', "nome vazio nao diz nada");
    }
}

/* Nenhum nome pode levar ' | ' nem '\n': a linha do arranques.txt e separada
 * por ' | ' como a do eventos.log, e um nome com o separador la dentro parte a
 * linha em duas para quem a ler com split. */
void test_nomes_nao_partem_a_linha(void) {
    for (int r = 0; r <= 15; r++) {
        const char *n = motivo_reset_nome(r);
        TEST_ASSERT_NOT_NULL(n);
        TEST_ASSERT_NULL_MESSAGE(strchr(n, '|'), "nome com separador");
        TEST_ASSERT_NULL_MESSAGE(strchr(n, '\n'), "nome com quebra de linha");
        TEST_ASSERT_NULL_MESSAGE(strchr(n, ' '), "nome com espaco");
    }
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_task_wdt_tem_nome_proprio);
    RUN_TEST(test_os_dois_watchdogs_nao_se_confundem);
    RUN_TEST(test_poweron_e_panico_nao_se_confundem);
    RUN_TEST(test_motivo_desconhecido_nao_devolve_nulo);
    RUN_TEST(test_nomes_nao_partem_a_linha);
    return UNITY_END();
}
