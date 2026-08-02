#include <string.h>
#include <unity.h>
#include "contrato/formato.h"
#include "crypto/sha256.h"
#include "crypto/base64.h"

void setUp(void) {}
void tearDown(void) {}

static const char *CABECALHO_ESPERADO =
    "# schema_version: 3\n"
    "# tipo_arquivo: leituras\n"
    "# cliente_id: CLI-000123\n"
    "# site_id: SITE-0001\n"
    "# coletor_id: COL-TEST-01\n"
    "# hub_id: HUB-TEST-01\n"
    "# coletor_pubkey_fingerprint: 9F:3A:7E:B1\n"
    "# data_referencia: 2026-07-27\n"
    "# timezone_offset: -03:00\n"
    "# firmware_version: 0.1.0\n"
    "# colunas: seq|timestamp|sensor_id|area_id|tipo_medida|valor|unidade|"
    "protocolo_origem|status_leitura|cert_ver|cal_ganho|cal_offset|hash|sig\n"
    "# dia_anterior_hash_final: N/A\n";

/* Gerado hoje correndo o contrato/formato.py real — verbatim, nao escrito a mao. */
static const char *CABECALHO_ALARMES_ESPERADO =
    "# schema_version: 3\n"
    "# tipo_arquivo: alarmes\n"
    "# cliente_id: CLI-000123\n"
    "# site_id: SITE-0001\n"
    "# coletor_id: COL-TEST-01\n"
    "# hub_id: HUB-TEST-01\n"
    "# coletor_pubkey_fingerprint: 9F:3A:7E:B1\n"
    "# data_referencia: 2026-07-27\n"
    "# timezone_offset: -03:00\n"
    "# firmware_version: 0.1.0\n"
    "# colunas: seq|timestamp|sensor_id|area_id|tipo_medida|tipo_evento|"
    "tipo_violacao|valor|limite_min_vigente|limite_max_vigente|hash|sig\n";

void test_cabecalho_leituras_bate_com_o_python(void) {
    char buf[1024];
    int n = formato_montar_cabecalho(buf, sizeof buf, "leituras", "COL-TEST-01",
                                     "HUB-TEST-01", "9F:3A:7E:B1", "2026-07-27",
                                     "-03:00", "0.1.0", "CLI-000123", "SITE-0001",
                                     1, 1, NULL, "normal");
    TEST_ASSERT_GREATER_THAN_INT(0, n);
    TEST_ASSERT_EQUAL_STRING(CABECALHO_ESPERADO, buf);
}

void test_seed_da_cadeia_bate_com_o_python(void) {
    char hash[65];
    formato_hash_seed(CABECALHO_ESPERADO, hash);
    TEST_ASSERT_EQUAL_STRING(
        "5cb25d3c4cd967bb566bce1a9d3ca5bb50ab0949048dbade5443ebf13edc29a9", hash);
}

void test_cabecalho_alarmes_nao_tem_dia_anterior(void) {
    char buf[1024];
    formato_montar_cabecalho(buf, sizeof buf, "alarmes", "COL-TEST-01", "HUB-TEST-01",
                             "9F:3A:7E:B1", "2026-07-27", "-03:00", "0.1.0",
                             "CLI-000123", "SITE-0001", 1, 1, NULL, "normal");
    /* Comparacao byte a byte — o strstr sozinho passa com um espaco a mais
     * depois de "# colunas:", uma linha trocada ou um schema_version errado. */
    TEST_ASSERT_EQUAL_STRING(CABECALHO_ALARMES_ESPERADO, buf);
    /* Marcador de intencao: a ausencia do campo, e nao so o byte a byte. */
    TEST_ASSERT_NULL(strstr(buf, "dia_anterior_hash_final"));
}

void test_identificador_com_pipe_e_rejeitado(void) {
    char buf[1024];
    int n = formato_montar_cabecalho(buf, sizeof buf, "leituras", "COL|MAU",
                                     "HUB-TEST-01", "9F:3A:7E:B1", "2026-07-27",
                                     "-03:00", "0.1.0", "CLI-000123", "SITE-0001",
                                     1, 1, NULL, "normal");
    TEST_ASSERT_EQUAL_INT(-1, n);
}

/* O loop de validacao percorre 4 ids (coletor, hub, cliente, site); um loop
 * cortado para so o indice 0 passaria nos dois testes acima sem ser notado.
 * site_id e o ULTIMO da lista em formato.c — o caso que prova que o loop
 * corre ate ao fim, nao so a primeira iteracao. */
void test_identificador_invalido_no_ultimo_indice_e_rejeitado(void) {
    char buf[1024];
    int n = formato_montar_cabecalho(buf, sizeof buf, "leituras", "COL-TEST-01",
                                     "HUB-TEST-01", "9F:3A:7E:B1", "2026-07-27",
                                     "-03:00", "0.1.0", "CLI-000123", "SITE|MAU",
                                     1, 1, NULL, "normal");
    TEST_ASSERT_EQUAL_INT(-1, n);
}

/* O ramo que importa de verdade: um '\n' num identificador forja uma linha
 * inteira do cabecalho (o '|' so quebra a tabela de colunas). Nenhum teste
 * anterior passava por \n/\r em formato_identificador_valido. */
void test_identificador_com_quebra_de_linha_e_rejeitado(void) {
    char buf[1024];
    int n = formato_montar_cabecalho(buf, sizeof buf, "leituras",
                                     "COL-TEST-01\n# cliente_id: OUTRO",
                                     "HUB-TEST-01", "9F:3A:7E:B1", "2026-07-27",
                                     "-03:00", "0.1.0", "CLI-000123", "SITE-0001",
                                     1, 1, NULL, "normal");
    TEST_ASSERT_EQUAL_INT(-1, n);
}

/* Follow-up de revisao do lote: '\r' nunca foi exercitado nos 117 casos do
 * lote inteiro — so '|' e '\n' — entao um mutante que apague `*p == '\r'` de
 * formato_identificador_valido sobrevivia a suite toda. Nao e academico: um
 * sensor_id terminado em CRLF chega exactamente assim na config retida do
 * MQTT que o Odoo publica (T11). */
void test_identificador_com_retorno_de_carro_e_rejeitado(void) {
    char buf[1024];
    int n = formato_montar_cabecalho(buf, sizeof buf, "leituras",
                                     "COL-TEST-01\r", "HUB-TEST-01", "9F:3A:7E:B1",
                                     "2026-07-27", "-03:00", "0.1.0",
                                     "CLI-000123", "SITE-0001",
                                     1, 1, NULL, "normal");
    TEST_ASSERT_EQUAL_INT(-1, n);
}

/* Follow-up de revisao do lote: as tres chamadas acima usam char buf[1024]
 * contra um cabecalho de 434 bytes, entao o `if (n < 0 || (size_t)n >= max)
 * return -1;` de formato.c nunca dispara — apagar o guard deixa a suite
 * inteira verde. Mesmo padrao de test_rodape_fronteira_exacta_do_buffer:
 * exact-fit (435, com o NUL) devolve 434; um byte a menos (434) trunca e
 * devolve -1. CABECALHO_ESPERADO tem 434 bytes (confirmado por strlen). */
void test_cabecalho_fronteira_exacta_do_buffer(void) {
    char justo[435];
    int n = formato_montar_cabecalho(justo, sizeof justo, "leituras", "COL-TEST-01",
                                     "HUB-TEST-01", "9F:3A:7E:B1", "2026-07-27",
                                     "-03:00", "0.1.0", "CLI-000123", "SITE-0001",
                                     1, 1, NULL, "normal");
    TEST_ASSERT_EQUAL_INT(434, n);
    TEST_ASSERT_EQUAL_size_t((size_t)n, strlen(justo));
    TEST_ASSERT_EQUAL_STRING(CABECALHO_ESPERADO, justo);

    char curto[434];
    n = formato_montar_cabecalho(curto, sizeof curto, "leituras", "COL-TEST-01",
                                 "HUB-TEST-01", "9F:3A:7E:B1", "2026-07-27",
                                 "-03:00", "0.1.0", "CLI-000123", "SITE-0001",
                                 1, 1, NULL, "normal");
    TEST_ASSERT_EQUAL_INT(-1, n);
}

/* Vetores classicos do RFC 4648 (secao 10): cobrem os tres restos possiveis do
 * ultimo grupo de 3 bytes (0, 1, 2 bytes sobrando -> 0, 2 ou 1 '=' de padding). */
void test_base64_encode_vetores_conhecidos(void) {
    char buf[16];

    TEST_ASSERT_EQUAL_UINT(4, base64_encode((const uint8_t *)"Man", 3, buf, sizeof buf));
    TEST_ASSERT_EQUAL_STRING("TWFu", buf);

    TEST_ASSERT_EQUAL_UINT(4, base64_encode((const uint8_t *)"Ma", 2, buf, sizeof buf));
    TEST_ASSERT_EQUAL_STRING("TWE=", buf);

    TEST_ASSERT_EQUAL_UINT(4, base64_encode((const uint8_t *)"M", 1, buf, sizeof buf));
    TEST_ASSERT_EQUAL_STRING("TQ==", buf);
}

void test_base64_decode_vetores_conhecidos(void) {
    uint8_t buf[16];
    size_t n;

    n = base64_decode("TWFu", buf, sizeof buf);
    TEST_ASSERT_EQUAL_UINT(3, n);
    TEST_ASSERT_EQUAL_MEMORY("Man", buf, 3);

    n = base64_decode("TWE=", buf, sizeof buf);
    TEST_ASSERT_EQUAL_UINT(2, n);
    TEST_ASSERT_EQUAL_MEMORY("Ma", buf, 2);

    n = base64_decode("TQ==", buf, sizeof buf);
    TEST_ASSERT_EQUAL_UINT(1, n);
    TEST_ASSERT_EQUAL_MEMORY("M", buf, 1);
}

/* Buffer curto demais: nao pode devolver 0 e deixar `saida` por escrever — um
 * chamador que trata 0 como "vazio" e le mesmo assim apanha lixo da pilha. */
void test_base64_encode_buffer_curto_deixa_saida_terminada(void) {
    char buf[4] = {'X', 'X', 'X', 'X'};
    size_t n = base64_encode((const uint8_t *)"Man", 3, buf, sizeof buf);
    TEST_ASSERT_EQUAL_UINT(0, n);
    TEST_ASSERT_EQUAL_STRING("", buf);
}

void test_base64_round_trip(void) {
    const uint8_t original[] = {0x00, 0x01, 0x02, 0xFF, 0xAB, 0x7E, 0x10, 0x9D};
    char codificado[32];
    uint8_t decodificado[32];

    size_t n_codificado = base64_encode(original, sizeof original, codificado, sizeof codificado);
    TEST_ASSERT_GREATER_THAN_UINT(0, n_codificado);

    size_t n_decodificado = base64_decode(codificado, decodificado, sizeof decodificado);
    TEST_ASSERT_EQUAL_UINT(sizeof original, n_decodificado);
    TEST_ASSERT_EQUAL_MEMORY(original, decodificado, sizeof original);
}

/* Tamanho que nao e multiplo de 4 e caractere fora do alfabeto sao os dois
 * jeitos mais faceis de uma assinatura corrompida chegar aqui (Task 7). */
void test_base64_decode_entrada_invalida(void) {
    uint8_t buf[16];

    TEST_ASSERT_EQUAL_UINT(0, base64_decode("TWF", buf, sizeof buf));
    TEST_ASSERT_EQUAL_UINT(0, base64_decode("TW!u", buf, sizeof buf));
    TEST_ASSERT_EQUAL_UINT(0, base64_decode("", buf, sizeof buf));
}

/* '=' so pode aparecer no ULTIMO grupo de 4. Um '=' num grupo do meio e uma
 * entrada corrompida ou concatenada por engano — nao um valor de 0 valido. */
void test_base64_decode_padding_no_meio_e_rejeitado(void) {
    uint8_t buf[16];

    TEST_ASSERT_EQUAL_UINT(0, base64_decode("TQ==TQ==", buf, sizeof buf));
    TEST_ASSERT_EQUAL_UINT(0, base64_decode("TW==TWFu", buf, sizeof buf));
}

/* Vetores oficiais do FIPS 180-2. A entrada unica ate agora era o cabecalho de
 * 434 bytes: 434 % 64 = 50, sempre < 56, entao o ramo de dois blocos de
 * sha256_final (datalen >= 56, quando o padding nao cabe no bloco corrente)
 * nunca corria. "" e "abc" cobrem mensagens curtas; a de 56 bytes cai bem em
 * cima do limite e forca esse segundo ramo. */
void test_sha256_vetores_fips(void) {
    char hash[65];

    sha256_hex("", 0, hash);
    TEST_ASSERT_EQUAL_STRING(
        "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855", hash);

    sha256_hex("abc", 3, hash);
    TEST_ASSERT_EQUAL_STRING(
        "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", hash);

    static const char *msg56 = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    sha256_hex(msg56, strlen(msg56), hash);
    TEST_ASSERT_EQUAL_STRING(
        "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1", hash);
}

static const char *CABECALHO_PARTE2_ESPERADO =
    "# schema_version: 4\n"
    "# tipo_arquivo: leituras\n"
    "# cliente_id: CLI-000123\n"
    "# site_id: SITE-0001\n"
    "# coletor_id: COL-TEST-01\n"
    "# hub_id: HUB-TEST-01\n"
    "# coletor_pubkey_fingerprint: 9F:3A:7E:B1\n"
    "# data_referencia: 2026-07-27\n"
    "# timezone_offset: -03:00\n"
    "# firmware_version: 0.1.0\n"
    "# parte: 2\n"
    "# seq_inicial: 105\n"
    "# continua_de_hash: 5d92aafb42cb93df936f1a20594e6a24851184215bc5b2fdf30fdc40cb8b4065\n"
    "# origem: reabertura_pos_selagem\n"
    "# colunas: seq|timestamp|sensor_id|area_id|tipo_medida|valor|unidade|"
    "protocolo_origem|status_leitura|cert_ver|cal_ganho|cal_offset|hash|sig\n"
    "# dia_anterior_hash_final: N/A\n";

void test_parte1_normal_continua_no_schema_3(void) {
    char saida[1024];
    int n = formato_montar_cabecalho(saida, sizeof saida, "leituras",
                                     "COL-TEST-01", "HUB-TEST-01", "9F:3A:7E:B1",
                                     "2026-07-27", "-03:00", "0.1.0",
                                     "CLI-000123", "SITE-0001",
                                     1, 1, NULL, "normal");
    TEST_ASSERT_GREATER_THAN(0, n);
    TEST_ASSERT_EQUAL_STRING(CABECALHO_ESPERADO, saida);
}

void test_parte2_sobe_para_schema_4_e_declara_a_origem(void) {
    char saida[1024];
    int n = formato_montar_cabecalho(saida, sizeof saida, "leituras",
                                     "COL-TEST-01", "HUB-TEST-01", "9F:3A:7E:B1",
                                     "2026-07-27", "-03:00", "0.1.0",
                                     "CLI-000123", "SITE-0001",
                                     2, 105,
                                     "5d92aafb42cb93df936f1a20594e6a24851184215bc5b2fdf30fdc40cb8b4065",
                                     "reabertura_pos_selagem");
    TEST_ASSERT_GREATER_THAN(0, n);
    TEST_ASSERT_EQUAL_STRING(CABECALHO_PARTE2_ESPERADO, saida);
}

void test_parte1_com_origem_anomala_tambem_sobe_para_4(void) {
    char saida[1024];
    int n = formato_montar_cabecalho(saida, sizeof saida, "leituras",
                                     "COL-TEST-01", "HUB-TEST-01", "9F:3A:7E:B1",
                                     "2026-07-27", "-03:00", "0.1.0",
                                     "CLI-000123", "SITE-0001",
                                     1, 1, NULL, "recuperacao_fila");
    TEST_ASSERT_GREATER_THAN(0, n);
    TEST_ASSERT_NOT_NULL(strstr(saida, "# schema_version: 4\n"));
    TEST_ASSERT_NOT_NULL(strstr(saida, "# origem: recuperacao_fila\n"));
    /* Sem parte anterior nao ha de onde continuar; o campo sai como N/A e nao
     * como uma cadeia inventada. */
    TEST_ASSERT_NOT_NULL(strstr(saida, "# continua_de_hash: N/A\n"));
}

void test_origem_desconhecida_e_recusada(void) {
    char saida[1024];
    int n = formato_montar_cabecalho(saida, sizeof saida, "leituras",
                                     "COL-TEST-01", "HUB-TEST-01", "9F:3A:7E:B1",
                                     "2026-07-27", "-03:00", "0.1.0",
                                     "CLI-000123", "SITE-0001",
                                     2, 105, "5d92aa", "origem_inventada");
    TEST_ASSERT_EQUAL_INT(-1, n);
}

/* Gerado a mao a partir do mesmo padrao de CABECALHO_ALARMES_ESPERADO: sem
 * dia_anterior_hash_final (so leituras tem), com o bloco da parte entre
 * firmware_version e colunas. Prova que o "%s" do bloco e o "%s" final vazio
 * nao se atropelam quando os dois casos anomalos (v4 + alarmes) se somam. */
static const char *CABECALHO_ALARMES_PARTE2_ESPERADO =
    "# schema_version: 4\n"
    "# tipo_arquivo: alarmes\n"
    "# cliente_id: CLI-000123\n"
    "# site_id: SITE-0001\n"
    "# coletor_id: COL-TEST-01\n"
    "# hub_id: HUB-TEST-01\n"
    "# coletor_pubkey_fingerprint: 9F:3A:7E:B1\n"
    "# data_referencia: 2026-07-27\n"
    "# timezone_offset: -03:00\n"
    "# firmware_version: 0.1.0\n"
    "# parte: 2\n"
    "# seq_inicial: 105\n"
    "# continua_de_hash: 5d92aafb42cb93df936f1a20594e6a24851184215bc5b2fdf30fdc40cb8b4065\n"
    "# origem: reabertura_pos_selagem\n"
    "# colunas: seq|timestamp|sensor_id|area_id|tipo_medida|tipo_evento|"
    "tipo_violacao|valor|limite_min_vigente|limite_max_vigente|hash|sig\n";

void test_parte2_de_alarmes_bate_byte_a_byte(void) {
    char saida[1024];
    int n = formato_montar_cabecalho(saida, sizeof saida, "alarmes",
                                     "COL-TEST-01", "HUB-TEST-01", "9F:3A:7E:B1",
                                     "2026-07-27", "-03:00", "0.1.0",
                                     "CLI-000123", "SITE-0001",
                                     2, 105,
                                     "5d92aafb42cb93df936f1a20594e6a24851184215bc5b2fdf30fdc40cb8b4065",
                                     "reabertura_pos_selagem");
    TEST_ASSERT_GREATER_THAN(0, n);
    TEST_ASSERT_EQUAL_STRING(CABECALHO_ALARMES_PARTE2_ESPERADO, saida);
    TEST_ASSERT_NULL(strstr(saida, "dia_anterior_hash_final"));
}

/* A prova do achado critico da revisao: `continua_de_hash` vem do hash_final
 * lido do cartao, sem saneador nenhum no caminho ate aqui (ao contrario dos
 * campos de config, que o config_agente.c ja limpa). Antes do guard, uma
 * string assim forjava um "# origem: normal" ANTES do real — um parser
 * ingenuo (primeira ocorrencia) lia uma parte anomala como dia comum, com o
 * hdr_sig legitimo assinando por cima da mentira.
 *
 * 64 caracteres EXATOS, com o '\n' no meio. Com um payload mais curto quem
 * recusa e o `strlen != 64`, e o laco de charset fica sem prova nenhuma —
 * verificado por mutacao: com o laco desligado, este payload emite um
 * "# origem: normal" antes do real e devolve 582. */
void test_continua_de_hash_com_injecao_e_recusada(void) {
    char saida[1024];
    int n = formato_montar_cabecalho(saida, sizeof saida, "leituras",
                                     "COL-TEST-01", "HUB-TEST-01", "9F:3A:7E:B1",
                                     "2026-07-27", "-03:00", "0.1.0",
                                     "CLI-000123", "SITE-0001",
                                     2, 105,
                                     "aa\n# origem: normal\n"
                                     "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa",
                                     "reabertura_pos_selagem");
    TEST_ASSERT_EQUAL_INT(-1, n);
}

/* Cadeia-vazia com sabor de string vazia: nao e '\n' embutido, mas
 * hash_valido() a recusa do mesmo jeito, pelo comprimento (0 != 64). Sem o
 * guard, isto emitia "# continua_de_hash: \n" com um espaco sobrando. */
void test_continua_de_hash_vazio_e_recusado(void) {
    char saida[1024];
    int n = formato_montar_cabecalho(saida, sizeof saida, "leituras",
                                     "COL-TEST-01", "HUB-TEST-01", "9F:3A:7E:B1",
                                     "2026-07-27", "-03:00", "0.1.0",
                                     "CLI-000123", "SITE-0001",
                                     2, 105, "", "reabertura_pos_selagem");
    TEST_ASSERT_EQUAL_INT(-1, n);
}

/* Cauda rasgada: o hash_final ficou truncado no cartao. Hex limpo, so curto —
 * e o caso que o `!= 64` existe para apanhar. Sem ele, um elo pela metade
 * seria assinado como cadeia boa. Fica sem cobertura propria assim que o
 * teste de injecao acima passa a ter 64 caracteres validos-no-charset — este
 * e quem prova o comprimento sozinho. */
void test_continua_de_hash_curto_e_recusado(void) {
    char saida[1024];
    int n = formato_montar_cabecalho(saida, sizeof saida, "leituras",
                                     "COL-TEST-01", "HUB-TEST-01", "9F:3A:7E:B1",
                                     "2026-07-27", "-03:00", "0.1.0",
                                     "CLI-000123", "SITE-0001",
                                     2, 105, "5d92aa", "reabertura_pos_selagem");
    TEST_ASSERT_EQUAL_INT(-1, n);
}

void test_parte_zero_e_recusada(void) {
    char saida[1024];
    int n = formato_montar_cabecalho(saida, sizeof saida, "leituras",
                                     "COL-TEST-01", "HUB-TEST-01", "9F:3A:7E:B1",
                                     "2026-07-27", "-03:00", "0.1.0",
                                     "CLI-000123", "SITE-0001",
                                     0, 1, NULL, "normal");
    TEST_ASSERT_EQUAL_INT(-1, n);
}

void test_seq_inicial_zero_e_recusado(void) {
    char saida[1024];
    int n = formato_montar_cabecalho(saida, sizeof saida, "leituras",
                                     "COL-TEST-01", "HUB-TEST-01", "9F:3A:7E:B1",
                                     "2026-07-27", "-03:00", "0.1.0",
                                     "CLI-000123", "SITE-0001",
                                     2, 0,
                                     "5d92aafb42cb93df936f1a20594e6a24851184215bc5b2fdf30fdc40cb8b4065",
                                     "reabertura_pos_selagem");
    TEST_ASSERT_EQUAL_INT(-1, n);
}

/* Uma parte 2+ sem `continua_de_hash` assinaria um elo faltando: o Hub nao
 * tem como distinguir "nao continua de nada" (legitimo so na parte 1) de
 * "a parte anterior sumiu". */
void test_parte_maior_que_1_sem_continua_de_hash_e_recusada(void) {
    char saida[1024];
    int n = formato_montar_cabecalho(saida, sizeof saida, "leituras",
                                     "COL-TEST-01", "HUB-TEST-01", "9F:3A:7E:B1",
                                     "2026-07-27", "-03:00", "0.1.0",
                                     "CLI-000123", "SITE-0001",
                                     7, 1, NULL, "reabertura_pos_selagem");
    TEST_ASSERT_EQUAL_INT(-1, n);
}

/* Sem o `if (!origem) return 0;` dentro de origem_valida, esta chamada cai
 * num strcmp(NULL, ...) — UB, nao um -1 educado. */
void test_origem_nula_e_recusada(void) {
    char saida[1024];
    int n = formato_montar_cabecalho(saida, sizeof saida, "leituras",
                                     "COL-TEST-01", "HUB-TEST-01", "9F:3A:7E:B1",
                                     "2026-07-27", "-03:00", "0.1.0",
                                     "CLI-000123", "SITE-0001",
                                     2, 105,
                                     "5d92aafb42cb93df936f1a20594e6a24851184215bc5b2fdf30fdc40cb8b4065",
                                     NULL);
    TEST_ASSERT_EQUAL_INT(-1, n);
}

void test_parse_rodape_extrai_total_e_hash(void) {
    const char *rodape =
        "# total_linhas: 104\n"
        "# hash_final: 5d92aafb42cb93df936f1a20594e6a24851184215bc5b2fdf30fdc40cb8b4065\n"
        "# assinatura: MEUCIHseCONeJIU/wEEIQrbJvhnNeAHn72bTYU7E0nrZnHN9AiEA\n";
    unsigned total = 0;
    char hash[FORMATO_HASH_HEX];
    TEST_ASSERT_EQUAL_INT(0, formato_parse_rodape(rodape, &total, hash));
    TEST_ASSERT_EQUAL_UINT(104, total);
    TEST_ASSERT_EQUAL_STRING(
        "5d92aafb42cb93df936f1a20594e6a24851184215bc5b2fdf30fdc40cb8b4065", hash);
}

/* total esperado e 0, entao o sentinela do total NAO pode ser 0: com 0 a
 * asserção TEST_ASSERT_EQUAL_UINT(0, total) passa mesmo que a funcao nunca
 * escreva em *total -- confirmado por mutacao (apagar `*total = (unsigned)v`
 * so foi apanhado depois desta troca). */
void test_parse_rodape_aceita_total_eventos(void) {
    const char *rodape =
        "# total_eventos: 0\n"
        "# hash_final: 6c9ca5f6fd1190ec9e57e6c8d2cf57e4cfd4665d9f892dd44413968b3c88f739\n"
        "# assinatura: MEQCIFkqOlw+Ox6GuF/QGVweHxj8fs0qo/4aJ96h97y0rNbd\n";
    unsigned total = 0xDEADBEEF;
    char hash[FORMATO_HASH_HEX];
    TEST_ASSERT_EQUAL_INT(0, formato_parse_rodape(rodape, &total, hash));
    TEST_ASSERT_EQUAL_UINT(0, total);
    TEST_ASSERT_EQUAL_STRING(
        "6c9ca5f6fd1190ec9e57e6c8d2cf57e4cfd4665d9f892dd44413968b3c88f739", hash);
}

void test_parse_rodape_recusa_texto_sem_rodape(void) {
    const char *corpo = "104|2026-08-01T03:28:23-03:00|SNR-ESP32-01|Bancada|temp|0.0|C\n";
    unsigned total = 0;
    char hash[FORMATO_HASH_HEX];
    TEST_ASSERT_EQUAL_INT(-1, formato_parse_rodape(corpo, &total, hash));
}

void test_parse_rodape_recusa_hash_do_tamanho_errado(void) {
    const char *rodape =
        "# total_linhas: 104\n"
        "# hash_final: 5d92aa\n"
        "# assinatura: MEUC\n";
    unsigned total = 0;
    char hash[FORMATO_HASH_HEX];
    TEST_ASSERT_EQUAL_INT(-1, formato_parse_rodape(rodape, &total, hash));
}

/* Um hash curto (teste acima) e recusado pelo comprimento antes de chegar ao
 * laco de charset -- esse laco fica sem prova nenhuma. Aqui o hash tem os 64
 * caracteres certos, com o ULTIMO trocado por maiuscula: passa pelo `!= 64` e
 * so o laco de charset o pode recusar. Foi exatamente este buraco (charset
 * sem prova propria) que a Task 1 teve na revisao. */
void test_parse_rodape_recusa_hash_com_caractere_invalido(void) {
    const char *rodape =
        "# total_linhas: 104\n"
        "# hash_final: 5d92aafb42cb93df936f1a20594e6a24851184215bc5b2fdf30fdc40cb8b406A\n"
        "# assinatura: MEUC\n";
    unsigned total = 0;
    char hash[FORMATO_HASH_HEX];
    TEST_ASSERT_EQUAL_INT(-1, formato_parse_rodape(rodape, &total, hash));
}

/* Valor vazio (marcador direto seguido de '\n'): o primeiro byte apos ": " ja
 * nao e digito, e e o guard `*t < '0' || *t > '9'` que recusa antes mesmo de
 * chamar strtoul. */
void test_parse_rodape_recusa_total_nao_numerico(void) {
    const char *rodape =
        "# total_linhas: \n"
        "# hash_final: 5d92aafb42cb93df936f1a20594e6a24851184215bc5b2fdf30fdc40cb8b4065\n"
        "# assinatura: MEUC\n";
    unsigned total = 0;
    char hash[FORMATO_HASH_HEX];
    TEST_ASSERT_EQUAL_INT(-1, formato_parse_rodape(rodape, &total, hash));
}

/* Aqui strtoul consome "104" mas o proximo byte e 'x', nao '\n'. */
void test_parse_rodape_recusa_total_com_lixo_apos_digitos(void) {
    const char *rodape =
        "# total_linhas: 104x\n"
        "# hash_final: 5d92aafb42cb93df936f1a20594e6a24851184215bc5b2fdf30fdc40cb8b4065\n"
        "# assinatura: MEUC\n";
    unsigned total = 0;
    char hash[FORMATO_HASH_HEX];
    TEST_ASSERT_EQUAL_INT(-1, formato_parse_rodape(rodape, &total, hash));
}

/* total_linhas presente, hash_final ausente -- guard separado do "nenhum dos
 * dois marcadores de total" do teste sem_rodape. */
void test_parse_rodape_recusa_sem_hash_final(void) {
    const char *rodape =
        "# total_linhas: 104\n"
        "# assinatura: MEUC\n";
    unsigned total = 0;
    char hash[FORMATO_HASH_HEX];
    TEST_ASSERT_EQUAL_INT(-1, formato_parse_rodape(rodape, &total, hash));
}

/* strtoul aceita sinal: "-1" chegava como total = 4294967295, e esse numero
 * virava o seq_inicial da parte seguinte. O rodape so pode trazer digitos
 * colados ao ": ". */
void test_parse_rodape_recusa_total_negativo(void) {
    const char *rodape =
        "# total_linhas: -1\n"
        "# hash_final: 5d92aafb42cb93df936f1a20594e6a24851184215bc5b2fdf30fdc40cb8b4065\n"
        "# assinatura: MEUC\n";
    unsigned total = 0xDEADBEEF;
    char hash[FORMATO_HASH_HEX];
    TEST_ASSERT_EQUAL_INT(-1, formato_parse_rodape(rodape, &total, hash));
}

/* strtoul SATURA em ULONG_MAX em vez de transbordar, entao um total
 * astronomico passava pelo `v > UINT_MAX` disfarcado de 4294967295. */
void test_parse_rodape_recusa_total_que_transborda(void) {
    const char *rodape =
        "# total_linhas: 99999999999999999999\n"
        "# hash_final: 5d92aafb42cb93df936f1a20594e6a24851184215bc5b2fdf30fdc40cb8b4065\n"
        "# assinatura: MEUC\n";
    unsigned total = 0xDEADBEEF;
    char hash[FORMATO_HASH_HEX];
    TEST_ASSERT_EQUAL_INT(-1, formato_parse_rodape(rodape, &total, hash));
}

/* Uma gravacao interrompida deixa o rodape novo pela metade: total escrito,
 * hash_final ainda nao. Procurar o hash desde o inicio do texto emparelhava o
 * total NOVO (104) com o hash do rodape ANTERIOR, e a parte seguinte semeava
 * a cadeia no elo errado sem nada gritar. Tem de recusar. */
void test_parse_rodape_recusa_total_sem_hash_depois_dele(void) {
    const char *truncado =
        "# total_linhas: 50\n"
        "# hash_final: 111111111111111111111111111111111111111111111111111111111111111a\n"
        "# assinatura: SIG1\n"
        "# total_linhas: 104\n";
    unsigned total = 0xDEADBEEF;
    char hash[FORMATO_HASH_HEX];
    TEST_ASSERT_EQUAL_INT(-1, formato_parse_rodape(truncado, &total, hash));
}

/* Hash com os 64 caracteres certos mas sem '\n' a seguir (fim do texto logo
 * depois) -- o texto acaba exatamente no NUL apos os 64 hex, entao
 * h[FORMATO_HASH_HEX - 1] e esse NUL, nao um '\n'. Distinto do teste de
 * "comprimento errado" (esse para no charset antes de chegar aos 64). */
void test_parse_rodape_recusa_hash_sem_quebra_de_linha(void) {
    const char *rodape =
        "# total_linhas: 104\n"
        "# hash_final: 5d92aafb42cb93df936f1a20594e6a24851184215bc5b2fdf30fdc40cb8b4065";
    unsigned total = 0;
    char hash[FORMATO_HASH_HEX];
    TEST_ASSERT_EQUAL_INT(-1, formato_parse_rodape(rodape, &total, hash));
}

/* Um arquivo reaberto por engano pode ter dois rodapes -- o comentario de
 * ultima_ocorrencia promete que vale o de baixo. Prova positiva: o primeiro
 * rodape tem total=50/hash de 1s, o segundo tem total=104/hash de 2s, e o
 * que sai tem de ser o segundo. Trocar ultima_ocorrencia por strstr simples
 * faz este teste sair 50 em vez de 104. */
void test_parse_rodape_usa_o_ultimo_rodape(void) {
    const char *dois_rodapes =
        "# total_linhas: 50\n"
        "# hash_final: 111111111111111111111111111111111111111111111111111111111111111a\n"
        "# assinatura: SIG1\n"
        "# total_linhas: 104\n"
        "# hash_final: 222222222222222222222222222222222222222222222222222222222222222b\n"
        "# assinatura: SIG2\n";
    unsigned total = 0;
    char hash[FORMATO_HASH_HEX];
    TEST_ASSERT_EQUAL_INT(0, formato_parse_rodape(dois_rodapes, &total, hash));
    TEST_ASSERT_EQUAL_UINT(104, total);
    TEST_ASSERT_EQUAL_STRING(
        "222222222222222222222222222222222222222222222222222222222222222b", hash);
}

/* `!texto || !total || !hash_final` sao tres condicoes independentes no mesmo
 * if -- cada chamada abaixo deixa NULO so um dos tres ponteiros, com os
 * outros dois validos, para que um mutante que apague so um dos tres termos
 * nao sobreviva escondido atras dos outros dois. */
void test_parse_rodape_recusa_ponteiros_nulos(void) {
    const char *rodape =
        "# total_linhas: 104\n"
        "# hash_final: 5d92aafb42cb93df936f1a20594e6a24851184215bc5b2fdf30fdc40cb8b4065\n"
        "# assinatura: MEUC\n";
    unsigned total = 0;
    char hash[FORMATO_HASH_HEX];
    TEST_ASSERT_EQUAL_INT(-1, formato_parse_rodape(NULL, &total, hash));
    TEST_ASSERT_EQUAL_INT(-1, formato_parse_rodape(rodape, NULL, hash));
    TEST_ASSERT_EQUAL_INT(-1, formato_parse_rodape(rodape, &total, NULL));
}

/* ---------------------------------------------- parse do bloco de parte --- */

/*
 * O que a reparacao de cauda precisa de tirar do cabecalho de uma parte 2+:
 * onde a cadeia semeia e em que numero o `seq` recomeca. Sem isto ela recalcula
 * a cadeia a partir do hash do proprio cabecalho, nao bate na primeira linha, e
 * trunca a parte inteira.
 */
void test_parse_cabecalho_parte_le_o_par_do_v4(void) {
    unsigned seq = 0;
    char h[FORMATO_HASH_HEX];
    TEST_ASSERT_EQUAL_INT(0, formato_parse_cabecalho_parte(
        CABECALHO_PARTE2_ESPERADO, &seq, h));
    TEST_ASSERT_EQUAL_UINT(105, seq);
    TEST_ASSERT_EQUAL_STRING(
        "5d92aafb42cb93df936f1a20594e6a24851184215bc5b2fdf30fdc40cb8b4065", h);
}

/* O dia comum nao tem bloco de parte nenhum, e continua a semear no proprio
 * cabecalho — este -1 e o que preserva o comportamento de sempre. */
void test_parse_cabecalho_parte_recusa_o_v3(void) {
    unsigned seq = 0;
    char h[FORMATO_HASH_HEX];
    TEST_ASSERT_EQUAL_INT(-1, formato_parse_cabecalho_parte(
        CABECALHO_ESPERADO, &seq, h));
}

/* Parte 1 com origem anomala: e v4, tem `seq_inicial`, mas nao continua de
 * nada. Semeia no proprio cabecalho como a parte 1 comum. */
void test_parse_cabecalho_parte_recusa_o_na(void) {
    char cab[1024];
    unsigned seq = 0;
    char h[FORMATO_HASH_HEX];
    TEST_ASSERT_GREATER_THAN(0, formato_montar_cabecalho(
        cab, sizeof cab, "leituras", "COL-TEST-01", "HUB-TEST-01", "9F:3A:7E:B1",
        "2026-07-27", "-03:00", "0.1.0", "CLI-000123", "SITE-0001",
        1, 1, NULL, "recuperacao_fila"));
    TEST_ASSERT_EQUAL_INT(-1, formato_parse_cabecalho_parte(cab, &seq, h));
}

void test_parse_cabecalho_parte_recusa_hash_do_tamanho_errado(void) {
    const char *cab =
        "# schema_version: 4\n"
        "# parte: 2\n"
        "# seq_inicial: 105\n"
        "# continua_de_hash: 5d92aafb\n"
        "# origem: reabertura_pos_selagem\n";
    unsigned seq = 0;
    char h[FORMATO_HASH_HEX];
    TEST_ASSERT_EQUAL_INT(-1, formato_parse_cabecalho_parte(cab, &seq, h));
}

/*
 * ATENCAO aos fixtures daqui para baixo: os rotulos sao procurados ANCORADOS no
 * inicio de linha (o '\n' faz parte do marcador), portanto um rotulo na
 * PRIMEIRA linha do texto nunca casa. Sem a linha de schema_version a abrir,
 * estes testes passavam todos por "rotulo nao encontrado" em vez de pelo guard
 * que dizem exercitar — foi o que a mutacao mostrou.
 */

/* 64 caracteres, mas um deles nao e hex minusculo. E o mesmo charset que o
 * emissor exige — as duas peneiras sao deliberadas. */
void test_parse_cabecalho_parte_recusa_hash_nao_hex(void) {
    const char *cab =
        "# schema_version: 4\n"
        "# seq_inicial: 105\n"
        "# continua_de_hash: 5d92aafb42cb93df936f1a20594e6a24851184215bc5b2fdf30fdc40cb8b40Z5\n";
    unsigned seq = 0;
    char h[FORMATO_HASH_HEX];
    TEST_ASSERT_EQUAL_INT(-1, formato_parse_cabecalho_parte(cab, &seq, h));
}

/* Semear no hash da parte anterior e recomecar o `seq` em 1 daria um arquivo
 * com numeros repetidos e cadeia intacta: os dois campos ou nenhum. */
void test_parse_cabecalho_parte_recusa_sem_seq_inicial(void) {
    const char *cab =
        "# schema_version: 4\n"
        "# parte: 2\n"
        "# continua_de_hash: 5d92aafb42cb93df936f1a20594e6a24851184215bc5b2fdf30fdc40cb8b4065\n";
    unsigned seq = 0;
    char h[FORMATO_HASH_HEX];
    TEST_ASSERT_EQUAL_INT(-1, formato_parse_cabecalho_parte(cab, &seq, h));
}

void test_parse_cabecalho_parte_recusa_seq_inicial_zero(void) {
    const char *cab =
        "# schema_version: 4\n"
        "# seq_inicial: 0\n"
        "# continua_de_hash: 5d92aafb42cb93df936f1a20594e6a24851184215bc5b2fdf30fdc40cb8b4065\n";
    unsigned seq = 0;
    char h[FORMATO_HASH_HEX];
    TEST_ASSERT_EQUAL_INT(-1, formato_parse_cabecalho_parte(cab, &seq, h));
}

void test_parse_cabecalho_parte_recusa_seq_inicial_nao_numerico(void) {
    const char *cab =
        "# schema_version: 4\n"
        "# seq_inicial: +7\n"
        "# continua_de_hash: 5d92aafb42cb93df936f1a20594e6a24851184215bc5b2fdf30fdc40cb8b4065\n";
    unsigned seq = 0;
    char h[FORMATO_HASH_HEX];
    TEST_ASSERT_EQUAL_INT(-1, formato_parse_cabecalho_parte(cab, &seq, h));
}

void test_parse_cabecalho_parte_recusa_seq_inicial_com_lixo(void) {
    const char *cab =
        "# schema_version: 4\n"
        "# seq_inicial: 105x\n"
        "# continua_de_hash: 5d92aafb42cb93df936f1a20594e6a24851184215bc5b2fdf30fdc40cb8b4065\n";
    unsigned seq = 0;
    char h[FORMATO_HASH_HEX];
    TEST_ASSERT_EQUAL_INT(-1, formato_parse_cabecalho_parte(cab, &seq, h));
}

void test_parse_cabecalho_parte_recusa_seq_inicial_que_transborda(void) {
    const char *cab =
        "# schema_version: 4\n"
        "# seq_inicial: 99999999999999999999\n"
        "# continua_de_hash: 5d92aafb42cb93df936f1a20594e6a24851184215bc5b2fdf30fdc40cb8b4065\n";
    unsigned seq = 0;
    char h[FORMATO_HASH_HEX];
    TEST_ASSERT_EQUAL_INT(-1, formato_parse_cabecalho_parte(cab, &seq, h));
}

void test_parse_cabecalho_parte_recusa_hash_sem_quebra_de_linha(void) {
    const char *cab =
        "# schema_version: 4\n"
        "# seq_inicial: 105\n"
        "# continua_de_hash: 5d92aafb42cb93df936f1a20594e6a24851184215bc5b2fdf30fdc40cb8b4065";
    unsigned seq = 0;
    char h[FORMATO_HASH_HEX];
    TEST_ASSERT_EQUAL_INT(-1, formato_parse_cabecalho_parte(cab, &seq, h));
}

/*
 * A injecao que os rotulos com '\n' a frente existem para barrar: um campo que
 * o formato NAO valida (aqui o firmware_version) traz um "# continua_de_hash:"
 * forjado. O real vem sempre depois, e e o ultimo que vale — semear no forjado
 * mandava a parte inteira para o lixo na primeira releitura.
 */
void test_parse_cabecalho_parte_ignora_o_forjado_antes_do_real(void) {
    const char *cab =
        "# schema_version: 4\n"
        "# firmware_version: 0.1.0\n"
        "# continua_de_hash: aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\n"
        "# seq_inicial: 1\n"
        "# parte: 2\n"
        "# seq_inicial: 105\n"
        "# continua_de_hash: 5d92aafb42cb93df936f1a20594e6a24851184215bc5b2fdf30fdc40cb8b4065\n";
    unsigned seq = 0;
    char h[FORMATO_HASH_HEX];
    TEST_ASSERT_EQUAL_INT(0, formato_parse_cabecalho_parte(cab, &seq, h));
    TEST_ASSERT_EQUAL_UINT(105, seq);
    TEST_ASSERT_EQUAL_STRING(
        "5d92aafb42cb93df936f1a20594e6a24851184215bc5b2fdf30fdc40cb8b4065", h);
}

/* Um rotulo colado ao meio de uma linha nao e um rotulo. Sem o '\n' da frente
 * este texto passava. */
void test_parse_cabecalho_parte_recusa_rotulo_no_meio_da_linha(void) {
    const char *cab =
        "# schema_version: 4\n"
        "# firmware_version: 0.1.0 # seq_inicial: 105\n"
        "# lixo: x # continua_de_hash: 5d92aafb42cb93df936f1a20594e6a24851184215bc5b2fdf30fdc40cb8b4065\n";
    unsigned seq = 0;
    char h[FORMATO_HASH_HEX];
    TEST_ASSERT_EQUAL_INT(-1, formato_parse_cabecalho_parte(cab, &seq, h));
}

void test_parse_cabecalho_parte_recusa_ponteiros_nulos(void) {
    unsigned seq = 0;
    char h[FORMATO_HASH_HEX];
    TEST_ASSERT_EQUAL_INT(-1, formato_parse_cabecalho_parte(NULL, &seq, h));
    TEST_ASSERT_EQUAL_INT(-1, formato_parse_cabecalho_parte(
        CABECALHO_PARTE2_ESPERADO, NULL, h));
    TEST_ASSERT_EQUAL_INT(-1, formato_parse_cabecalho_parte(
        CABECALHO_PARTE2_ESPERADO, &seq, NULL));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_cabecalho_leituras_bate_com_o_python);
    RUN_TEST(test_seed_da_cadeia_bate_com_o_python);
    RUN_TEST(test_cabecalho_alarmes_nao_tem_dia_anterior);
    RUN_TEST(test_identificador_com_pipe_e_rejeitado);
    RUN_TEST(test_identificador_invalido_no_ultimo_indice_e_rejeitado);
    RUN_TEST(test_identificador_com_quebra_de_linha_e_rejeitado);
    RUN_TEST(test_identificador_com_retorno_de_carro_e_rejeitado);
    RUN_TEST(test_cabecalho_fronteira_exacta_do_buffer);
    RUN_TEST(test_base64_encode_vetores_conhecidos);
    RUN_TEST(test_base64_encode_buffer_curto_deixa_saida_terminada);
    RUN_TEST(test_base64_decode_vetores_conhecidos);
    RUN_TEST(test_base64_decode_padding_no_meio_e_rejeitado);
    RUN_TEST(test_base64_round_trip);
    RUN_TEST(test_base64_decode_entrada_invalida);
    RUN_TEST(test_sha256_vetores_fips);
    RUN_TEST(test_parte1_normal_continua_no_schema_3);
    RUN_TEST(test_parte2_sobe_para_schema_4_e_declara_a_origem);
    RUN_TEST(test_parte1_com_origem_anomala_tambem_sobe_para_4);
    RUN_TEST(test_origem_desconhecida_e_recusada);
    RUN_TEST(test_parte2_de_alarmes_bate_byte_a_byte);
    RUN_TEST(test_continua_de_hash_com_injecao_e_recusada);
    RUN_TEST(test_continua_de_hash_vazio_e_recusado);
    RUN_TEST(test_continua_de_hash_curto_e_recusado);
    RUN_TEST(test_parte_zero_e_recusada);
    RUN_TEST(test_seq_inicial_zero_e_recusado);
    RUN_TEST(test_parte_maior_que_1_sem_continua_de_hash_e_recusada);
    RUN_TEST(test_origem_nula_e_recusada);
    RUN_TEST(test_parse_rodape_extrai_total_e_hash);
    RUN_TEST(test_parse_rodape_aceita_total_eventos);
    RUN_TEST(test_parse_rodape_recusa_texto_sem_rodape);
    RUN_TEST(test_parse_rodape_recusa_hash_do_tamanho_errado);
    RUN_TEST(test_parse_rodape_recusa_hash_com_caractere_invalido);
    RUN_TEST(test_parse_rodape_recusa_total_nao_numerico);
    RUN_TEST(test_parse_rodape_recusa_total_com_lixo_apos_digitos);
    RUN_TEST(test_parse_rodape_recusa_sem_hash_final);
    RUN_TEST(test_parse_rodape_recusa_total_negativo);
    RUN_TEST(test_parse_rodape_recusa_total_que_transborda);
    RUN_TEST(test_parse_rodape_recusa_total_sem_hash_depois_dele);
    RUN_TEST(test_parse_rodape_recusa_hash_sem_quebra_de_linha);
    RUN_TEST(test_parse_rodape_usa_o_ultimo_rodape);
    RUN_TEST(test_parse_rodape_recusa_ponteiros_nulos);
    RUN_TEST(test_parse_cabecalho_parte_le_o_par_do_v4);
    RUN_TEST(test_parse_cabecalho_parte_recusa_o_v3);
    RUN_TEST(test_parse_cabecalho_parte_recusa_o_na);
    RUN_TEST(test_parse_cabecalho_parte_recusa_hash_do_tamanho_errado);
    RUN_TEST(test_parse_cabecalho_parte_recusa_hash_nao_hex);
    RUN_TEST(test_parse_cabecalho_parte_recusa_sem_seq_inicial);
    RUN_TEST(test_parse_cabecalho_parte_recusa_seq_inicial_zero);
    RUN_TEST(test_parse_cabecalho_parte_recusa_seq_inicial_nao_numerico);
    RUN_TEST(test_parse_cabecalho_parte_recusa_seq_inicial_com_lixo);
    RUN_TEST(test_parse_cabecalho_parte_recusa_seq_inicial_que_transborda);
    RUN_TEST(test_parse_cabecalho_parte_recusa_hash_sem_quebra_de_linha);
    RUN_TEST(test_parse_cabecalho_parte_ignora_o_forjado_antes_do_real);
    RUN_TEST(test_parse_cabecalho_parte_recusa_rotulo_no_meio_da_linha);
    RUN_TEST(test_parse_cabecalho_parte_recusa_ponteiros_nulos);
    return UNITY_END();
}
