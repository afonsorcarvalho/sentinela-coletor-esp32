#ifndef CONTRATO_FMT_NUM_H
#define CONTRATO_FMT_NUM_H

#include <stddef.h>

/*
 * Formatacao numerica do lado C do contrato. NAO reproduz o str(valor) do
 * Python — e uma regra propria (%.4f aparado), deterministica e estavel.
 * O hash e calculado sobre o texto que este ficheiro escreve, entao o que
 * importa e essa estabilidade, nao igualdade com o repr() do Python. Ver
 * src/contrato/fmt_num.c para os limites conhecidos de divergencia.
 */

/* Sempre "%.4f" — usado nos coeficientes de calibracao (cal_ganho/cal_offset),
 * que o Python tambem escreve com quatro casas fixas. */
void fmt_coef(double v, char *saida, size_t max);

/* "%.4f" com zeros a direita removidos, mantendo pelo menos um digito
 * decimal (19.8000 -> 19.8, 18.0000 -> 18.0). Substitui o str(valor) do
 * Python para o campo `valor` da leitura. */
void fmt_valor(double v, char *saida, size_t max);

#endif
