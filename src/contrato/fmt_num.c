#include <stdio.h>
#include <string.h>
#include "contrato/fmt_num.h"

void fmt_coef(double v, char *saida, size_t max) {
    snprintf(saida, max, "%.4f", v);
}

/*
 * Limites conhecidos face ao str(valor) do Python (ver relatorio da Task 2):
 * - valores que o Python mostraria em notacao cientifica (ex.: 0.00005 ->
 *   "5e-05") saem daqui em decimal fixo de 4 casas ("0.0001") — formato
 *   diferente, mesmo quando o valor numerico bate;
 *   - valores com mais de 4 casas decimais significativas (ex.: 2.00004)
 *   sao arredondados a 4 casas antes de aparar, perdendo precisao que o
 *   Python preservaria.
 * Isto e deliberado: o hash e calculado sobre o texto que este ficheiro
 * escreve, entao a regra so precisa ser deterministica e estavel, nao
 * identica ao repr() do Python. Nao "corrigir" sem mudar o formato.py
 * tambem.
 */
void fmt_valor(double v, char *saida, size_t max) {
    snprintf(saida, max, "%.4f", v);
    char *ponto = strchr(saida, '.');
    if (!ponto) return;
    char *fim = saida + strlen(saida) - 1;
    while (fim > ponto + 1 && *fim == '0') { *fim = '\0'; fim--; }
}
