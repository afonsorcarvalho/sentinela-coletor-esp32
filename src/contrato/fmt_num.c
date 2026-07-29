#include <stdio.h>
#include <string.h>
#include "contrato/fmt_num.h"

void fmt_coef(double v, char *saida, size_t max) {
    if (max == 0) return; /* snprintf(., 0, .) nao escreve nem termina nada */
    snprintf(saida, max, "%.4f", v);
}

/*
 * Limites conhecidos face ao str(valor) do Python (ver relatorio da Task 2):
 * - abaixo de ~5e-5 o valor EMITIDO muda, nao so o formato: Python
 *   str(0.00005) e "5e-05" (o numero 0.00005), isto emite "0.0001" (o
 *   numero 0.0001) — factor de dois, nao uma questao de notacao;
 * - valores com mais de 4 casas decimais significativas (ex.: 2.00004)
 *   sao arredondados a 4 casas antes de aparar, perdendo precisao que o
 *   Python preservaria (2.00004 -> "2.0").
 * Isto e tolerado so porque o hash e calculado sobre o texto que este
 * ficheiro escreve — a regra precisa ser deterministica e estavel, nao
 * identica ao repr() do Python. Nao "corrigir" sem mudar o formato.py
 * tambem.
 *
 * strchr(saida, '.') tambem assume locale "C": um setlocale(LC_NUMERIC, ...)
 * que troque o separador decimal faz "%.4f" emitir "19,8000" e o apara-zeros
 * vira no-op silencioso (sem '.', a funcao devolve sem tocar no buffer).
 */
void fmt_valor(double v, char *saida, size_t max) {
    if (max == 0) return; /* snprintf(., 0, .) nao termina — strchr a seguir leria fora do buffer */
    snprintf(saida, max, "%.4f", v);
    char *ponto = strchr(saida, '.');
    if (!ponto) return;
    char *fim = saida + strlen(saida) - 1;
    while (fim > ponto + 1 && *fim == '0') { *fim = '\0'; fim--; }
}
