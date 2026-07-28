#include "medicao/filtro.h"

double filtro_ewma(ewma_t *e, double amostra, double alpha) {
    if (!e->iniciado) { e->valor = amostra; e->iniciado = 1; return e->valor; }
    e->valor = alpha * amostra + (1.0 - alpha) * e->valor;
    return e->valor;
}
