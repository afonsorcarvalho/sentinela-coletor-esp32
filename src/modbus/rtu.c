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
    /*
     * Varre o buffer a procura do frame em vez de exigir que ele comece no byte
     * zero. Um transceptor de direccao automatica corta bytes na virada TX->RX
     * e deixa lixo (0xFF/0x00) a frente da resposta; o CRC e que decide onde o
     * frame comeca de verdade. Sem isto uma resposta boa passa por ausencia,
     * que e o modo de falha mais caro que ha — parece hardware e e software.
     */
    for (size_t i = 0; i + 5 <= n; i++) {
        if (frame[i] != endereco_esperado) continue;

        const uint8_t *f = frame + i;
        size_t resto = n - i;
        uint8_t funcao = f[1];
        size_t tam;

        if (funcao == (uint8_t)(funcao_esperada | 0x80)) {
            tam = 5;                       /* endereco, funcao, codigo, crc */
        } else if (funcao == funcao_esperada) {
            tam = 3 + (size_t)f[2] + 2;
        } else {
            continue;
        }
        if (tam > resto) continue;

        uint16_t crc = rtu_crc16(f, tam - 2);
        if (f[tam - 2] != (uint8_t)(crc & 0xFF) || f[tam - 1] != (uint8_t)(crc >> 8)) continue;

        if (funcao != funcao_esperada) return -2;   /* excepcao Modbus */

        size_t bytes = f[2];
        if (bytes % 2 != 0 || bytes / 2 > max_regs) return -1;
        for (size_t r = 0; r < bytes / 2; r++) {
            registros[r] = (uint16_t)((f[3 + r * 2] << 8) | f[4 + r * 2]);
        }
        return (int)(bytes / 2);
    }
    return -1;
}
