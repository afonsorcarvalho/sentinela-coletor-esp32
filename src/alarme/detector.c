#include "alarme/detector.h"

evento_alarme_t detector_avaliar(estado_sensor_t *st, int status_ok, double valor,
                                 int tem_min, double lmin, int tem_max, double lmax,
                                 unsigned n, double margem) {
    evento_alarme_t ev = {0, 0, 0};
    if (!status_ok) return ev;               /* gate de plausibilidade */

    if (st->em_alarme) {
        int dentro_com_folga = (!tem_max || valor < lmax - margem) &&
                               (!tem_min || valor > lmin + margem);
        if (dentro_com_folga) {
            ev.houve_evento = 1;
            ev.tipo_evento = 2;              /* saida_alarme */
            ev.tipo_violacao = st->tipo_violacao;
            st->em_alarme = 0;
            st->tipo_violacao = 0;
            st->contador = 0;
        }
        return ev;
    }

    int acima = tem_max && valor > lmax;
    int abaixo = tem_min && valor < lmin;
    if (!acima && !abaixo) { st->contador = 0; return ev; }

    st->contador++;
    if (st->contador < n) return ev;

    st->em_alarme = 1;
    st->tipo_violacao = acima ? 1 : 2;
    st->contador = 0;
    ev.houve_evento = 1;
    ev.tipo_evento = 1;                      /* entrada_alarme */
    ev.tipo_violacao = st->tipo_violacao;
    return ev;
}
