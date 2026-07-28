#include <unity.h>
#include "ui/ui_calc.h"

void setUp(void) {}
void tearDown(void) {}

void test_densidade_invalida_cai_no_default(void) {
    TEST_ASSERT_EQUAL_INT(1, ui_calc_densidade_valida(1));
    TEST_ASSERT_EQUAL_INT(4, ui_calc_densidade_valida(4));
    TEST_ASSERT_EQUAL_INT(6, ui_calc_densidade_valida(6));
    TEST_ASSERT_EQUAL_INT(12, ui_calc_densidade_valida(12));
    /* Config errada nao pode deixar o painel sem tela. */
    TEST_ASSERT_EQUAL_INT(4, ui_calc_densidade_valida(0));
    TEST_ASSERT_EQUAL_INT(4, ui_calc_densidade_valida(5));
    TEST_ASSERT_EQUAL_INT(4, ui_calc_densidade_valida(-3));
    TEST_ASSERT_EQUAL_INT(4, ui_calc_densidade_valida(999));
}

void test_paginas_do_caso_tipico(void) {
    TEST_ASSERT_EQUAL_UINT(3, ui_calc_paginas(12, 4));
    TEST_ASSERT_EQUAL_UINT(2, ui_calc_paginas(12, 6));
    TEST_ASSERT_EQUAL_UINT(1, ui_calc_paginas(12, 12));
    TEST_ASSERT_EQUAL_UINT(12, ui_calc_paginas(12, 1));
}

void test_ultima_pagina_incompleta(void) {
    TEST_ASSERT_EQUAL_UINT(4, ui_calc_paginas(13, 4));  /* 3 cheias + 1 com um so */
    TEST_ASSERT_EQUAL_UINT(1, ui_calc_paginas(1, 4));
    TEST_ASSERT_EQUAL_UINT(2, ui_calc_paginas(7, 6));
}

/* Sem sensores a tela ficaria sem pagina nenhuma e o carrossel dividiria por
 * zero. Uma pagina vazia e onde se escreve "sem sensores na configuracao". */
void test_sem_sensores_ainda_ha_uma_pagina(void) {
    TEST_ASSERT_EQUAL_UINT(1, ui_calc_paginas(0, 4));
    TEST_ASSERT_EQUAL_UINT(1, ui_calc_paginas(0, 12));
}

void test_pagina_do_indice(void) {
    TEST_ASSERT_EQUAL_UINT(0, ui_calc_pagina_do_indice(0, 4));
    TEST_ASSERT_EQUAL_UINT(0, ui_calc_pagina_do_indice(3, 4));
    TEST_ASSERT_EQUAL_UINT(1, ui_calc_pagina_do_indice(4, 4));   /* fronteira */
    TEST_ASSERT_EQUAL_UINT(2, ui_calc_pagina_do_indice(11, 4));
    TEST_ASSERT_EQUAL_UINT(11, ui_calc_pagina_do_indice(11, 1));
}

void test_grade_de_cada_densidade(void) {
    int c, l;
    ui_calc_grade(1, &c, &l);   TEST_ASSERT_EQUAL_INT(1, c); TEST_ASSERT_EQUAL_INT(1, l);
    ui_calc_grade(4, &c, &l);   TEST_ASSERT_EQUAL_INT(2, c); TEST_ASSERT_EQUAL_INT(2, l);
    ui_calc_grade(6, &c, &l);   TEST_ASSERT_EQUAL_INT(3, c); TEST_ASSERT_EQUAL_INT(2, l);
    ui_calc_grade(12, &c, &l);  TEST_ASSERT_EQUAL_INT(4, c); TEST_ASSERT_EQUAL_INT(3, l);
}

void test_largura_da_grade(void) {
    TEST_ASSERT_EQUAL_INT(784, ui_calc_largura_grade(0));  /* 800 - 16 do puxador */
    TEST_ASSERT_EQUAL_INT(624, ui_calc_largura_grade(1));  /* menos 160 da coluna */
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_densidade_invalida_cai_no_default);
    RUN_TEST(test_paginas_do_caso_tipico);
    RUN_TEST(test_ultima_pagina_incompleta);
    RUN_TEST(test_sem_sensores_ainda_ha_uma_pagina);
    RUN_TEST(test_pagina_do_indice);
    RUN_TEST(test_grade_de_cada_densidade);
    RUN_TEST(test_largura_da_grade);
    return UNITY_END();
}
