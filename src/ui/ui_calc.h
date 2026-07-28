/*
 * Geometria do dashboard. Sem LVGL, sem estado — so contas.
 * Isolado assim porque e onde vivem os erros de fronteira (ultima pagina
 * incompleta, zero sensores, densidade invalida), e esses testam-se no host.
 */
#pragma once

#include <stddef.h>

#define UI_LARGURA_PAINEL 800
#define UI_LARGURA_PUXADOR 16
#define UI_LARGURA_COL_ALARMES 160

int    ui_calc_densidade_valida(int densidade);
size_t ui_calc_paginas(size_t n_sensores, int densidade);
size_t ui_calc_pagina_do_indice(size_t indice, int densidade);
void   ui_calc_grade(int densidade, int *colunas, int *linhas);
int    ui_calc_largura_grade(int tem_alarme);
