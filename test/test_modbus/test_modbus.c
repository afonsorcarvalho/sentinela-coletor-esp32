#include <stdint.h>
#include <unity.h>
#include "modbus/rtu.h"
#include "modbus/n4aib16.h"

void setUp(void) {}
void tearDown(void) {}

void test_crc16_de_frame_conhecido(void) {
    /* Frame padrao Modbus: addr 0x01, FC 0x04, reg 0x0000, qtd 0x0001 */
    const uint8_t f[] = {0x01, 0x04, 0x00, 0x00, 0x00, 0x01};
    TEST_ASSERT_EQUAL_HEX16(0xCA31, rtu_crc16(f, sizeof f));
}

void test_monta_frame_de_leitura_com_crc(void) {
    uint8_t f[8];
    size_t n = rtu_montar_leitura(f, 0x01, 0x04, 0x0000, 0x0001);
    TEST_ASSERT_EQUAL_UINT(8, n);
    TEST_ASSERT_EQUAL_HEX8(0x01, f[0]);
    TEST_ASSERT_EQUAL_HEX8(0x04, f[1]);
    TEST_ASSERT_EQUAL_HEX8(0x00, f[2]);
    TEST_ASSERT_EQUAL_HEX8(0x00, f[3]);
    TEST_ASSERT_EQUAL_HEX8(0x00, f[4]);
    TEST_ASSERT_EQUAL_HEX8(0x01, f[5]);
    uint16_t crc = rtu_crc16(f, 6);
    TEST_ASSERT_EQUAL_HEX8(crc & 0xFF, f[6]);          /* CRC little-endian */
    TEST_ASSERT_EQUAL_HEX8((crc >> 8) & 0xFF, f[7]);
}

void test_parse_de_resposta_valida(void) {
    uint8_t f[16] = {0x01, 0x04, 0x04, 0x01, 0x2C, 0x07, 0xD0};
    uint16_t crc = rtu_crc16(f, 7);
    f[7] = crc & 0xFF; f[8] = (crc >> 8) & 0xFF;
    uint16_t regs[8];
    int n = rtu_parse_resposta(f, 9, 0x01, 0x04, regs, 8);
    TEST_ASSERT_EQUAL_INT(2, n);
    TEST_ASSERT_EQUAL_UINT16(300, regs[0]);
    TEST_ASSERT_EQUAL_UINT16(2000, regs[1]);
}

void test_parse_rejeita_crc_errado(void) {
    uint8_t f[9] = {0x01, 0x04, 0x04, 0x01, 0x2C, 0x07, 0xD0, 0x00, 0x00};
    uint16_t regs[8];
    TEST_ASSERT_EQUAL_INT(-1, rtu_parse_resposta(f, 9, 0x01, 0x04, regs, 8));
}

void test_parse_detecta_excecao_modbus(void) {
    uint8_t f[5] = {0x01, 0x84, 0x02, 0x00, 0x00};
    uint16_t crc = rtu_crc16(f, 3);
    f[3] = crc & 0xFF; f[4] = (crc >> 8) & 0xFF;
    uint16_t regs[8];
    TEST_ASSERT_EQUAL_INT(-2, rtu_parse_resposta(f, 5, 0x01, 0x04, regs, 8));
}

void test_bruto_do_n4aib16_vira_miliamperes(void) {
    TEST_ASSERT_DOUBLE_WITHIN(1e-9,  3.0, n4aib16_bruto_para_ma(300));
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 20.0, n4aib16_bruto_para_ma(2000));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_crc16_de_frame_conhecido);
    RUN_TEST(test_monta_frame_de_leitura_com_crc);
    RUN_TEST(test_parse_de_resposta_valida);
    RUN_TEST(test_parse_rejeita_crc_errado);
    RUN_TEST(test_parse_detecta_excecao_modbus);
    RUN_TEST(test_bruto_do_n4aib16_vira_miliamperes);
    return UNITY_END();
}
