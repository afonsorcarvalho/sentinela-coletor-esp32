#ifndef MEDICAO_FILTRO_H
#define MEDICAO_FILTRO_H

/* Media movel exponencial, um estado por canal. `iniciado` a 0 faz a primeira
 * amostra passar intacta — arrancar de zero punha um degrau falso na tela e
 * podia disparar alarme no primeiro segundo. */
typedef struct {
    double valor;
    int iniciado;
} ewma_t;

/* alpha em (0,1]: quanto maior, menos suavizacao. O chamador salta a chamada
 * quando alpha e 0. */
double filtro_ewma(ewma_t *e, double amostra, double alpha);

#endif
