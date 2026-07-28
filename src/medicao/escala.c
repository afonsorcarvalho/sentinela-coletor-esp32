#include "medicao/escala.h"

double escala_map(double x, double in_min, double in_max,
                  double out_min, double out_max) {
    /* Faixa de entrada degenerada viria de config errada; devolver out_min e
     * previsivel e nao propaga NaN pela cadeia de hash abaixo. */
    if (in_min == in_max) return out_min;
    return out_min + (x - in_min) * (out_max - out_min) / (in_max - in_min);
}

double escala_calibrar(double nominal, double ganho, double offset) {
    return ganho * nominal + offset;
}

const char *escala_status(double valor, int tem_faixa_min, double faixa_min,
                          int tem_faixa_max, double faixa_max) {
    if (tem_faixa_min && valor < faixa_min) return "suspeito";
    if (tem_faixa_max && valor > faixa_max) return "suspeito";
    return "ok";
}
