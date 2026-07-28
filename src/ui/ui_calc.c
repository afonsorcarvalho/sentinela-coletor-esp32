#include "ui/ui_calc.h"

int ui_calc_densidade_valida(int densidade) {
    switch (densidade) {
        case 1: case 4: case 6: case 12: return densidade;
        default: return 4;
    }
}

size_t ui_calc_paginas(size_t n_sensores, int densidade) {
    int d = ui_calc_densidade_valida(densidade);
    if (n_sensores == 0) return 1;
    return (n_sensores + (size_t)d - 1) / (size_t)d;
}

size_t ui_calc_pagina_do_indice(size_t indice, int densidade) {
    return indice / (size_t)ui_calc_densidade_valida(densidade);
}

void ui_calc_grade(int densidade, int *colunas, int *linhas) {
    switch (ui_calc_densidade_valida(densidade)) {
        case 1:  *colunas = 1; *linhas = 1; break;
        case 6:  *colunas = 3; *linhas = 2; break;
        case 12: *colunas = 4; *linhas = 3; break;
        default: *colunas = 2; *linhas = 2; break;
    }
}

int ui_calc_largura_grade(int tem_alarme) {
    int l = UI_LARGURA_PAINEL - UI_LARGURA_PUXADOR;
    if (tem_alarme) l -= UI_LARGURA_COL_ALARMES;
    return l;
}
