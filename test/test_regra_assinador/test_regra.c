/* Tabela de verdade da unica decisao do assinador que pode apagar a identidade
 * do aparelho: gerar ou nao gerar uma chave nova.
 *
 * Corre no HOST. O caminho completo (blob corrompido a serio) so se exercita
 * numa placa e destroi a chave dela — mas a REGRA nao precisa de placa
 * nenhuma, e e onde estavam os dois defeitos que a revisao apanhou. */
#include <unity.h>

#include "crypto/assinador.h"

void setUp(void) {}
void tearDown(void) {}

/* Ordem dos argumentos: abriu_ns, tem_chave, tem_marca, pronto */

void test_placa_virgem_gera(void) {
    /* Namespace legivel (ou inexistente), sem chave, sem marca, nada em RAM.
     * E o unico caso em que gerar nao pode destruir nada. */
    TEST_ASSERT_EQUAL_INT(1, assinador_deve_gerar(1, 0, 0, 0));
}

void test_nao_conseguir_ler_nao_e_nao_haver(void) {
    /* I9: nvs_open a falhar por falta de memoria dava havia_marca = 0 e o
     * gerar_e_gravar, cujo ecp_gen_key liberta temporarios, chegava ao
     * nvs_open(READWRITE) ja com memoria e escrevia por cima de uma chave que
     * estava la o tempo todo. */
    TEST_ASSERT_EQUAL_INT(0, assinador_deve_gerar(0, 0, 0, 0));
    TEST_ASSERT_EQUAL_INT(0, assinador_deve_gerar(0, 1, 1, 0));
}

void test_chave_ilegivel_nao_se_sobrescreve(void) {
    /* K1: o blob existe mas nao fez parse (CRC). Sem marca, a versao anterior
     * gerava outra por cima — e o NVS colapsa CRC errado em NOT_FOUND, por isso
     * este caso e indistinguivel de "nao ha nada" se so se olhar para a marca. */
    TEST_ASSERT_EQUAL_INT(0, assinador_deve_gerar(1, 1, 0, 0));
    TEST_ASSERT_EQUAL_INT(0, assinador_deve_gerar(1, 1, 1, 0));
}

void test_marca_sozinha_ja_chega_para_recusar(void) {
    /* C2: chave desapareceu, marca ficou. Ja existiu uma identidade. */
    TEST_ASSERT_EQUAL_INT(0, assinador_deve_gerar(1, 0, 1, 0));
}

void test_chave_viva_em_ram_bloqueia(void) {
    /* C3: um segundo assinador_iniciar() que falhe a carregar nao pode gerar
     * por cima da que esta a assinar agora. */
    TEST_ASSERT_EQUAL_INT(0, assinador_deve_gerar(1, 0, 0, 1));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_placa_virgem_gera);
    RUN_TEST(test_nao_conseguir_ler_nao_e_nao_haver);
    RUN_TEST(test_chave_ilegivel_nao_se_sobrescreve);
    RUN_TEST(test_marca_sozinha_ja_chega_para_recusar);
    RUN_TEST(test_chave_viva_em_ram_bloqueia);
    return UNITY_END();
}
