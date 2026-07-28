#ifndef MODBUS_N4AIB16_H
#define MODBUS_N4AIB16_H

#include <stdint.h>

/*
 * N4AIB16: 16 canais analogicos. Le-se por funcao 0x04 (input registers), base
 * 0x0000; CH1..CH15 sao corrente e CH16 tensao. FC03 devolve excepcao 0x02
 * neste modulo — nao e opcao.
 * Referencia: hub/vendor/modbus-connector/drivers/n4aib16.py.
 */

/* 100 contagens por mA, medido no modulo real. Se um lote vier calibrado de
 * fabrica noutra escala, e aqui que se corrige — nao no ganho do sensor, que
 * pertence ao certificado de calibracao e vai gravado na linha. */
double n4aib16_bruto_para_ma(uint16_t bruto);

#endif
