#ifndef MEDICAO_ESCALA_H
#define MEDICAO_ESCALA_H

/*
 * Conversao de bruto para grandeza de engenharia.
 * Pipeline do contrato: bruto -> [map] -> nominal -> [ganho, offset] -> valor
 * gravado. Referencia: hub/leitor.py::_normalizar e
 * hub/vendor/modbus-connector/common/scaling.py.
 */

double escala_map(double x, double in_min, double in_max,
                  double out_min, double out_max);

/* ganho * nominal + offset. E a calibracao vigente da leitura: os mesmos
 * valores vao para as colunas cal_ganho/cal_offset da linha. */
double escala_calibrar(double nominal, double ganho, double offset);

/*
 * Gate de plausibilidade. Devolve "ok" ou "suspeito" — strings estaticas, sao
 * o status_leitura do contrato e vao directas para a linha e para a UI.
 * Faixa aqui e a faixa FISICA do transdutor, nao o limiar de alarme: valor
 * suspeito nao gera alarme nenhum (o detector so avalia leitura "ok").
 */
const char *escala_status(double valor, int tem_faixa_min, double faixa_min,
                          int tem_faixa_max, double faixa_max);

#endif
