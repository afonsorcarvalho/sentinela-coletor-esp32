#include "modbus/rtu.h"

uint16_t rtu_crc16(const uint8_t *dado, size_t n) {
    uint16_t crc = 0xFFFF;
    for (size_t i = 0; i < n; i++) {
        crc ^= dado[i];
        for (int b = 0; b < 8; b++) {
            crc = (crc & 1) ? (uint16_t)((crc >> 1) ^ 0xA001) : (uint16_t)(crc >> 1);
        }
    }
    return crc;
}

size_t rtu_montar_leitura(uint8_t *saida, uint8_t endereco, uint8_t funcao,
                          uint16_t reg_inicial, uint16_t qtd) {
    saida[0] = endereco;
    saida[1] = funcao;
    saida[2] = (uint8_t)(reg_inicial >> 8);
    saida[3] = (uint8_t)(reg_inicial & 0xFF);
    saida[4] = (uint8_t)(qtd >> 8);
    saida[5] = (uint8_t)(qtd & 0xFF);
    uint16_t crc = rtu_crc16(saida, 6);
    saida[6] = (uint8_t)(crc & 0xFF);
    saida[7] = (uint8_t)(crc >> 8);
    return 8;
}

int rtu_parse_resposta(const uint8_t *frame, size_t n, uint8_t endereco_esperado,
                       uint8_t funcao_esperada, uint16_t *registros, size_t max_regs) {
    if (n < 5) return -1;
    uint16_t crc = rtu_crc16(frame, n - 2);
    if (frame[n - 2] != (uint8_t)(crc & 0xFF) || frame[n - 1] != (uint8_t)(crc >> 8)) return -1;
    if (frame[0] != endereco_esperado) return -1;
    if (frame[1] == (uint8_t)(funcao_esperada | 0x80)) return -2;
    if (frame[1] != funcao_esperada) return -1;
    size_t bytes = frame[2];
    if (bytes % 2 != 0 || bytes / 2 > max_regs || n < 3 + bytes + 2) return -1;
    for (size_t i = 0; i < bytes / 2; i++) {
        registros[i] = (uint16_t)((frame[3 + i * 2] << 8) | frame[4 + i * 2]);
    }
    return (int)(bytes / 2);
}
