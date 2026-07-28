#ifndef ALARME_DETECTOR_H
#define ALARME_DETECTOR_H

/*
 * Deteccao de borda de alarme com histerese, por sensor.
 *
 * Referencia de comportamento: hub/detector_alarme.py no repositorio
 * odoo_sentinela. Quem decide a direccao da violacao e este modulo — e o unico
 * que ve a sequencia de leituras. A UI nao deve deduzi-la dos limites por sua
 * conta, senao as duas fontes discordam.
 */

/* tipo_violacao: 0 nenhum, 1 acima, 2 abaixo. */
typedef struct {
    char sensor_id[48];
    int em_alarme;
    int tipo_violacao;
    unsigned contador;
} estado_sensor_t;

/* tipo_evento: 0 nenhum, 1 entrada, 2 saida. */
typedef struct {
    int houve_evento;
    int tipo_evento;
    int tipo_violacao;
} evento_alarme_t;

/*
 * `status_ok` e o gate de plausibilidade: leitura que nao esta "ok" nao conta
 * nem para entrar nem para sair do alarme, e nem sequer mexe no contador.
 * `n` e quantas leituras consecutivas fora sao precisas para entrar; `margem`
 * e a folga exigida para sair, e evita o alarme a bater no limite.
 */
evento_alarme_t detector_avaliar(estado_sensor_t *st, int status_ok, double valor,
                                 int tem_min, double lmin, int tem_max, double lmax,
                                 unsigned n, double margem);

#endif
