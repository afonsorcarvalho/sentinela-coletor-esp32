#include "modbus/n4aib16.h"

#define CONTAGENS_POR_MA 100.0

double n4aib16_bruto_para_ma(uint16_t bruto) {
    return (double)bruto / CONTAGENS_POR_MA;
}
