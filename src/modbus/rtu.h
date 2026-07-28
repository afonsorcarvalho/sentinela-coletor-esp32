#ifndef MODBUS_RTU_H
#define MODBUS_RTU_H

#include <stddef.h>
#include <stdint.h>

/* CRC16 Modbus: polinomio 0xA001 (reflectido), semente 0xFFFF. Vai no frame em
 * little-endian, ao contrario de tudo o resto no protocolo, que e big-endian. */
uint16_t rtu_crc16(const uint8_t *dado, size_t n);

/* `saida` tem de ter 8 bytes. Devolve o tamanho do frame. */
size_t rtu_montar_leitura(uint8_t *saida, uint8_t endereco, uint8_t funcao,
                          uint16_t reg_inicial, uint16_t qtd);

/*
 * Devolve a quantidade de registadores lidos, -1 em CRC/endereco/funcao/tamanho
 * errados, -2 se for excepcao Modbus (funcao com o bit 0x80).
 * A distincao importa: -1 e barramento (ruido, terminacao, endereco duplicado)
 * e -2 e o dispositivo a responder que nao suporta o pedido — nao adianta
 * repetir, e config errada.
 */
int rtu_parse_resposta(const uint8_t *frame, size_t n, uint8_t endereco_esperado,
                       uint8_t funcao_esperada, uint16_t *registros, size_t max_regs);

#endif
