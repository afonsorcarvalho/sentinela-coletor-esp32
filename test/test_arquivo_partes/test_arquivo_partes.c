/* Segue o padrao do test_arquivo_cauda: inclui o .c para alcancar as funcoes
 * static. Nao ha outra forma de testar montar_caminhos sem a expor no header,
 * e expo-la so para o teste seria pior.
 *
 * Os tres stubs abaixo (assinador_fingerprint, assinador_assinar_hash,
 * armazenamento_montado) nao sao usados por nenhum teste desta suite — so
 * montar_caminhos e exercitada aqui — mas o #include do .c traz para esta
 * unidade de compilacao TODAS as funcoes de arquivo.c, incluindo as que os
 * chamam (criar, arquivo_registrar_linha). Sem os stubs o link falha por
 * simbolo indefinido mesmo que essas funcoes nunca sejam chamadas em runtime.
 * O host_posix.h resolve o mesmo problema para o fsync que forcar_ao_cartao
 * chama e que o CRT do Windows nao tem. */
#include <unity.h>
#include <string.h>
#include "host_posix.h"
#include "armazenamento/arquivo.c"

int assinador_fingerprint(char *saida) { strcpy(saida, "AA:BB:CC:DD"); return 0; }
int assinador_assinar_hash(const char *hash_hex, char *sig_b64, size_t max) {
    if (!hash_hex || !sig_b64 || strlen(hash_hex) != 64 || max < 16) return -1;
    snprintf(sig_b64, max, "SIG%.16s", hash_hex);
    return 0;
}
int armazenamento_montado(void) { return 1; }

void setUp(void) {}
void tearDown(void) {}

static arquivo_t modelo(void) {
    arquivo_t a;
    memset(&a, 0, sizeof a);
    snprintf(a.coletor_id, sizeof a.coletor_id, "COL-ESP32-01");
    snprintf(a.hub_id, sizeof a.hub_id, "HUB-0001A2F3");
    a.tipo = 0;   /* leituras */
    return a;
}

void test_parte1_mantem_o_nome_de_sempre(void) {
    arquivo_t a = modelo();
    char parcial[CAMINHO_MAX], txt[CAMINHO_MAX];
    TEST_ASSERT_EQUAL_INT(0, montar_caminhos(&a, "2026-08-01", 1, parcial, txt));
    TEST_ASSERT_EQUAL_STRING(
        SD_PONTO_MONTAGEM "/2026-08-01_HUB-0001A2F3-COL-ESP32-01_leituras.parcial", parcial);
    TEST_ASSERT_EQUAL_STRING(
        SD_PONTO_MONTAGEM "/2026-08-01_HUB-0001A2F3-COL-ESP32-01_leituras.txt", txt);
}

void test_parte2_ganha_o_sufixo_antes_da_extensao(void) {
    arquivo_t a = modelo();
    char parcial[CAMINHO_MAX], txt[CAMINHO_MAX];
    TEST_ASSERT_EQUAL_INT(0, montar_caminhos(&a, "2026-08-01", 2, parcial, txt));
    TEST_ASSERT_EQUAL_STRING(
        SD_PONTO_MONTAGEM "/2026-08-01_HUB-0001A2F3-COL-ESP32-01_leituras.p2.parcial", parcial);
    TEST_ASSERT_EQUAL_STRING(
        SD_PONTO_MONTAGEM "/2026-08-01_HUB-0001A2F3-COL-ESP32-01_leituras.p2.txt", txt);
}

void test_parte_zero_e_recusada(void) {
    arquivo_t a = modelo();
    char parcial[CAMINHO_MAX], txt[CAMINHO_MAX];
    TEST_ASSERT_EQUAL_INT(-1, montar_caminhos(&a, "2026-08-01", 0, parcial, txt));
}

void test_parte_acima_do_tecto_e_recusada(void) {
    arquivo_t a = modelo();
    char parcial[CAMINHO_MAX], txt[CAMINHO_MAX];
    TEST_ASSERT_EQUAL_INT(-1, montar_caminhos(&a, "2026-08-01",
                                              ARQUIVO_PARTES_MAX + 1, parcial, txt));
}

/*
 * Os quatro testes acima cobrem so dois dos guards de recusa (parte == 0 e
 * parte > ARQUIVO_PARTES_MAX). Os seguintes fecham os que faltam: cada um usa
 * uma entrada que viola SO o guard visado, para que apagar esse guard (e
 * nenhum outro) seja o que faz o teste falhar. Ver a tabela de mutacao no
 * relatorio da task.
 */

void test_data_com_tamanho_errado_e_recusada(void) {
    /* So digitos e hifens: nao esbarra em segmento_valido, so no strlen != 10. */
    arquivo_t a = modelo();
    char parcial[CAMINHO_MAX], txt[CAMINHO_MAX];
    TEST_ASSERT_EQUAL_INT(-1, montar_caminhos(&a, "2026-08-1", 1, parcial, txt));
}

void test_data_com_barra_e_recusada(void) {
    /* 10 caracteres exatos, so a barra e que e ilegal — isola segmento_valido(data). */
    arquivo_t a = modelo();
    char parcial[CAMINHO_MAX], txt[CAMINHO_MAX];
    TEST_ASSERT_EQUAL_INT(-1, montar_caminhos(&a, "2026-08/01", 1, parcial, txt));
}

void test_hub_id_com_barra_e_recusado(void) {
    arquivo_t a = modelo();
    snprintf(a.hub_id, sizeof a.hub_id, "HUB/0001A2F3");
    char parcial[CAMINHO_MAX], txt[CAMINHO_MAX];
    TEST_ASSERT_EQUAL_INT(-1, montar_caminhos(&a, "2026-08-01", 1, parcial, txt));
}

void test_coletor_id_com_barra_e_recusado(void) {
    arquivo_t a = modelo();
    snprintf(a.coletor_id, sizeof a.coletor_id, "COL/ESP32-01");
    char parcial[CAMINHO_MAX], txt[CAMINHO_MAX];
    TEST_ASSERT_EQUAL_INT(-1, montar_caminhos(&a, "2026-08-01", 1, parcial, txt));
}

void test_parte_no_tecto_e_aceite(void) {
    /* A fronteira do lado que PASSA. Sem isto, trocar `>` por `>=` no guard do
     * teto perde a parte 99 e nenhum teste acusa (mutante verificado). */
    arquivo_t a = modelo();
    char parcial[CAMINHO_MAX], txt[CAMINHO_MAX];
    TEST_ASSERT_EQUAL_INT(0, montar_caminhos(&a, "2026-08-01",
                                             ARQUIVO_PARTES_MAX, parcial, txt));
    TEST_ASSERT_EQUAL_STRING(
        SD_PONTO_MONTAGEM "/2026-08-01_HUB-0001A2F3-COL-ESP32-01_leituras.p99.parcial", parcial);
}

/*
 * O que NAO tem teste, de proposito:
 *
 * - O truncamento de `sufixo[8]`: com `parte` ja limitado a ARQUIVO_PARTES_MAX
 *   (99) pelo guard de cima, o maior sufixo possivel e ".p99" + NUL = 5 bytes,
 *   sempre dentro dos 8. Inatingivel por construcao (ver o comentario junto ao
 *   sufixo em arquivo.c).
 * - Os dois truncamentos de CAMINHO_MAX (parcial e txt): hub_id e coletor_id
 *   vem de campos char[48] do arquivo_t, portanto o pior caso (ids de 47
 *   caracteres, sufixo de parte maximo) e 136 bytes — sempre dentro dos 160
 *   (ver o comentario junto a CAMINHO_MAX em arquivo.c). Nao ha entrada valida
 *   que os alcance.
 */

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_parte1_mantem_o_nome_de_sempre);
    RUN_TEST(test_parte2_ganha_o_sufixo_antes_da_extensao);
    RUN_TEST(test_parte_zero_e_recusada);
    RUN_TEST(test_parte_acima_do_tecto_e_recusada);
    RUN_TEST(test_data_com_tamanho_errado_e_recusada);
    RUN_TEST(test_data_com_barra_e_recusada);
    RUN_TEST(test_hub_id_com_barra_e_recusado);
    RUN_TEST(test_coletor_id_com_barra_e_recusado);
    RUN_TEST(test_parte_no_tecto_e_aceite);
    return UNITY_END();
}
