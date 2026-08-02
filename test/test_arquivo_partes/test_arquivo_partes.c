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
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include "host_posix.h"

/*
 * O cartao que este teste nao tem.
 *
 * O `proxima_parte` decide varrendo o `existe()` do arquivo.c, que por sua vez
 * chama `stat`. No host nao ha diretorio de cartao nenhum, entao o teste tem de
 * dizer quais caminhos existem — e o `stat` e o lugar por onde se corta.
 *
 * NAO se intercepta o proprio `existe()`: um `#define existe stub_existe`
 * renomearia tambem a DEFINICAO dentro do arquivo.c, e as duas colidiam no
 * link. Como macro DE FUNCAO sobre o `stat`, a declaracao de tipo do arquivo.c
 * (`struct stat st;`) nao e tocada — nao vem parenteses a seguir — e so a
 * chamada e desviada. O <sys/stat.h> entra ANTES do #define, senao o proprio
 * cabecalho do sistema saia mutilado.
 *
 * De lambuja, isto exercita tambem o terceiro valor do `existe()`: com
 * `s_ilegivel` o stat falha com EIO e nao com ENOENT, que e o "nao se sabe".
 */
/* 128 caminhos porque um dos testes marca as 99 partes de uma vez; 256 bytes
 * cada porque o CAMINHO_MAX do arquivo.c so nasce no #include la de baixo, e
 * derivar dele aqui era impossivel. Folgado de proposito, como os buffers do
 * test_ftpd_proto: se encolher a constante encolhesse tambem a prova, o teste
 * voltava a passar por acaso. */
#define STUB_CAMINHOS_MAX 128
#define STUB_CAMINHO_MAX  256
static char s_existentes[STUB_CAMINHOS_MAX][STUB_CAMINHO_MAX];
static int s_n_existentes;
static int s_ilegivel;                              /* o cartao inteiro nao le */
static char s_ilegivel_um[STUB_CAMINHO_MAX];        /* so ESTE caminho nao le */

static void stub_reset(void) {
    s_n_existentes = 0;
    s_ilegivel = 0;
    s_ilegivel_um[0] = '\0';
}

static void stub_marcar(const char *caminho) {
    TEST_ASSERT_LESS_THAN_INT(STUB_CAMINHOS_MAX, s_n_existentes);
    snprintf(s_existentes[s_n_existentes++], STUB_CAMINHO_MAX, "%s", caminho);
}

/* Um caminho so a devolver "nao se sabe" e o caso realista: o FatFs erra a ler
 * um sector, nao o cartao inteiro. E e o unico jeito de separar os guards que
 * tratam o -1 dos que tratam o 0. */
static void stub_ilegivel_um(const char *caminho) {
    snprintf(s_ilegivel_um, sizeof s_ilegivel_um, "%s", caminho);
}

static int stub_stat(const char *caminho, struct stat *st) {
    (void)st;
    if (s_ilegivel || strcmp(caminho, s_ilegivel_um) == 0) {
        errno = EIO;                              /* FR_DISK_ERR chega assim */
        return -1;
    }
    for (int i = 0; i < s_n_existentes; i++) {
        if (strcmp(s_existentes[i], caminho) == 0) return 0;
    }
    errno = ENOENT;
    return -1;
}

#undef stat
#define stat(caminho, buf) stub_stat((caminho), (buf))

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

/* Os campos que o formato_montar_cabecalho exige e que os testes de caminho nao
 * precisavam de ter — so o teste que abre um arquivo de verdade os usa. */
static void preencher_ids(arquivo_t *a) {
    snprintf(a->cliente_id, sizeof a->cliente_id, "CLI-000123");
    snprintf(a->site_id, sizeof a->site_id, "SITE-0001");
    snprintf(a->firmware, sizeof a->firmware, "0.1.0");
    snprintf(a->tz_offset, sizeof a->tz_offset, "-03:00");
}

#if defined(_WIN32)
#include <direct.h>
#define criar_dir_teste() _mkdir(SD_PONTO_MONTAGEM)
#else
#define criar_dir_teste() mkdir(SD_PONTO_MONTAGEM, 0777)
#endif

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
 *
 * E, do arquivo_abrir, os cinco guards cuja mutacao SOBREVIVE — verificados um
 * a um, nao presumidos:
 *
 * - `parte == 0`: apagar o `if` nao muda o retorno. Com parte 0 o `a->parte`
 *   vai a zero e o formato_montar_cabecalho recusa-o (test_parte_zero_e_recusada,
 *   no test_formato), portanto o criar() devolve -1 na mesma. O guard existe
 *   pelo LOG — e a unica linha que diz a um humano que o dia bateu no teto de
 *   partes — e para nao depender dessa coincidencia.
 * - `montar_caminhos(parte - 1)`: inalcancavel. O proxima_parte parou DEPOIS da
 *   parte anterior, o que so acontece se o montar_caminhos dela ja tiver
 *   devolvido 0, com os mesmos ids, a mesma data e um sufixo mais curto.
 * - `fopen(parcial, "ab")` nulo e o `fopen` do ler_rodape_do_txt: os dois vem
 *   logo depois de um `existe()` que confirmou o arquivo. So uma corrida com
 *   outro processo os alcanca, e nao ha outro processo no coletor.
 * - o `rewind` do ler_rodape_do_txt: mutante EQUIVALENTE. Um fseek que falha
 *   deixa a posicao onde estava, e depois do fopen ela e zero — exactamente
 *   onde o rewind a poria. Fica escrito porque depender disso e depender de
 *   uma nota de rodape do POSIX.
 */

/* ------------------------------------------------------- proxima_parte --- */

#define BASE SD_PONTO_MONTAGEM "/2026-08-01_HUB-0001A2F3-COL-ESP32-01_leituras"

/* Os dois buffers de saida do proxima_parte, para os testes que so olham para
 * o numero da parte. */
#define CAMINHOS char parcial[CAMINHO_MAX], txt[CAMINHO_MAX]

void test_proxima_parte_e_1_quando_o_dia_esta_vazio(void) {
    arquivo_t a = modelo();
    CAMINHOS;
    stub_reset();
    TEST_ASSERT_EQUAL_UINT(1, proxima_parte(&a, "2026-08-01", parcial, txt));
    /* E devolve os caminhos DELA — quem chama nao repete o montar_caminhos. */
    TEST_ASSERT_EQUAL_STRING(BASE ".parcial", parcial);
    TEST_ASSERT_EQUAL_STRING(BASE ".txt", txt);
}

void test_proxima_parte_salta_as_ja_seladas(void) {
    arquivo_t a = modelo();
    CAMINHOS;
    stub_reset();
    stub_marcar(BASE ".txt");
    stub_marcar(BASE ".p2.txt");
    TEST_ASSERT_EQUAL_UINT(3, proxima_parte(&a, "2026-08-01", parcial, txt));
}

/*
 * A varredura olha SO para o `.txt`. Um `.parcial` e um trecho aberto, e e
 * justamente esse que se retoma — salta-lo abria uma parte nova a cada arranque
 * e deixava a anterior por selar para sempre.
 */
void test_proxima_parte_nao_salta_um_parcial_aberto(void) {
    arquivo_t a = modelo();
    CAMINHOS;
    stub_reset();
    stub_marcar(BASE ".parcial");
    TEST_ASSERT_EQUAL_UINT(1, proxima_parte(&a, "2026-08-01", parcial, txt));
}

/* Um buraco no meio nao inventa partes: a primeira LIVRE e a 2, mesmo com a 3
 * ja selada. Sem isto uma parte perdida arrastava a numeracao para diante e a
 * cadeia deixava de fechar. */
void test_proxima_parte_e_a_primeira_livre_e_nao_a_maior(void) {
    arquivo_t a = modelo();
    CAMINHOS;
    stub_reset();
    stub_marcar(BASE ".txt");
    stub_marcar(BASE ".p3.txt");
    TEST_ASSERT_EQUAL_UINT(2, proxima_parte(&a, "2026-08-01", parcial, txt));
}

/* O teto: com as 99 seladas nao ha parte livre, e zero nao e uma parte — quem
 * chama tem de o ler como erro. */
void test_proxima_parte_e_zero_com_o_dia_todo_selado(void) {
    arquivo_t a = modelo();
    char parcial[CAMINHO_MAX], txt[CAMINHO_MAX];
    stub_reset();
    for (unsigned p = 1; p <= ARQUIVO_PARTES_MAX; p++) {
        TEST_ASSERT_EQUAL_INT(0, montar_caminhos(&a, "2026-08-01", p, parcial, txt));
        stub_marcar(txt);
    }
    TEST_ASSERT_EQUAL_UINT(0, proxima_parte(&a, "2026-08-01", parcial, txt));
}

/*
 * "Nao se sabe" nao e "nao existe". O `existe()` devolve -1 quando o stat falha
 * por outra coisa que nao ENOENT (o FR_DISK_ERR do FatFs chega assim), e tomar
 * isso por "livre" mandava o arquivo_abrir criar um `.parcial` por cima de uma
 * parte que talvez ja estivesse selada.
 */
void test_proxima_parte_e_zero_quando_o_diretorio_nao_se_le(void) {
    arquivo_t a = modelo();
    CAMINHOS;
    stub_reset();
    s_ilegivel = 1;
    TEST_ASSERT_EQUAL_UINT(0, proxima_parte(&a, "2026-08-01", parcial, txt));
}

/*
 * O -1 numa parte SO. E o caso realista — o FatFs erra a ler um sector, nao o
 * cartao inteiro — e e o unico que separa o `ha < 0` do `!ha` logo abaixo: sem
 * este guard a parte 1 ficaria com estado desconhecido e a varredura seguia
 * para a 2, abrindo uma parte nova por cima de um dia que talvez ja estivesse
 * escrito.
 */
void test_proxima_parte_e_zero_se_uma_parte_so_nao_se_le(void) {
    arquivo_t a = modelo();
    CAMINHOS;
    stub_reset();
    stub_ilegivel_um(BASE ".txt");     /* so a parte 1; as outras dizem ENOENT */
    TEST_ASSERT_EQUAL_UINT(0, proxima_parte(&a, "2026-08-01", parcial, txt));
}

/* A fronteira do lado que PASSA: com 1..98 seladas, a livre e a 99 — o teto,
 * nao o teto menos um. */
void test_proxima_parte_chega_ao_teto(void) {
    arquivo_t a = modelo();
    CAMINHOS;
    stub_reset();
    for (unsigned p = 1; p < ARQUIVO_PARTES_MAX; p++) {
        TEST_ASSERT_EQUAL_INT(0, montar_caminhos(&a, "2026-08-01", p, parcial, txt));
        stub_marcar(txt);
    }
    TEST_ASSERT_EQUAL_UINT(ARQUIVO_PARTES_MAX,
                           proxima_parte(&a, "2026-08-01", parcial, txt));
}

/* Data invalida: o montar_caminhos recusa logo na parte 1 e nao se chega a
 * olhar para o cartao. */
void test_proxima_parte_e_zero_com_data_invalida(void) {
    arquivo_t a = modelo();
    CAMINHOS;
    stub_reset();
    TEST_ASSERT_EQUAL_UINT(0, proxima_parte(&a, "2026-8-1", parcial, txt));
}

/* ------------------------------------------- arquivo_dia_tem_selado ------ */

/*
 * A pergunta que a coleta faz ANTES de abrir, para escolher a `origem`. Olha so
 * para a parte 1 — as partes selam-se por ordem — e por isso o `.txt` dela e a
 * resposta inteira.
 */
void test_dia_tem_selado_ve_o_txt_da_parte1(void) {
    arquivo_t a = modelo();
    stub_reset();
    stub_marcar(BASE ".txt");
    TEST_ASSERT_EQUAL_INT(1, arquivo_dia_tem_selado(&a, "2026-08-01"));
}

void test_dia_vazio_nao_tem_selado(void) {
    arquivo_t a = modelo();
    stub_reset();
    TEST_ASSERT_EQUAL_INT(0, arquivo_dia_tem_selado(&a, "2026-08-01"));
}

/*
 * Um `.parcial` e um trecho ABERTO, nao selado. Confundi-los poria `origem:
 * reabertura_pos_selagem` — e portanto um schema_version 4 — na retomada
 * banal de um dia que a energia apanhou a meio, em que nada de anomalo
 * aconteceu. E o que separa este `existe(txt)` de um `existe(parcial)`.
 */
void test_parcial_aberto_nao_conta_como_selado(void) {
    arquivo_t a = modelo();
    stub_reset();
    stub_marcar(BASE ".parcial");
    TEST_ASSERT_EQUAL_INT(0, arquivo_dia_tem_selado(&a, "2026-08-01"));
}

/*
 * Cartao ilegivel e 0 e nao 1, e isso e uma decisao e nao um descuido: o
 * `existe()` devolve -1 para "nao se sabe", e um `!= 0` no lugar do `== 1`
 * lia-o como "esta selado". O pior que o 0 faz e nascer uma parte com `origem:
 * normal`; o `== 1` ao contrario poria uma origem anomala num dia limpo. Quem
 * NAO pode adivinhar e o arquivo_abrir, e esse tem o seu proprio guard.
 */
void test_cartao_ilegivel_nao_conta_como_selado(void) {
    arquivo_t a = modelo();
    stub_reset();
    s_ilegivel = 1;
    TEST_ASSERT_EQUAL_INT(0, arquivo_dia_tem_selado(&a, "2026-08-01"));
}

/* Nome ilegal nao chega a olhar para o cartao. Sem este guard o `txt` ia para o
 * `existe()` por preencher. */
void test_dia_tem_selado_com_data_invalida_e_zero(void) {
    arquivo_t a = modelo();
    stub_reset();
    stub_marcar(BASE ".txt");
    TEST_ASSERT_EQUAL_INT(0, arquivo_dia_tem_selado(&a, "2026-8-1"));
}

void test_dia_tem_selado_recusa_ponteiros_nulos(void) {
    arquivo_t a = modelo();
    stub_reset();
    stub_marcar(BASE ".txt");
    TEST_ASSERT_EQUAL_INT(0, arquivo_dia_tem_selado(NULL, "2026-08-01"));
    TEST_ASSERT_EQUAL_INT(0, arquivo_dia_tem_selado(&a, NULL));
}

/* ---------------------------------------------- guards do arquivo_abrir --- */

void test_abrir_recusa_ponteiros_nulos(void) {
    arquivo_t a = modelo();
    stub_reset();
    TEST_ASSERT_EQUAL_INT(-1, arquivo_abrir(NULL, "2026-08-01", FORMATO_ORIGEM_NORMAL));
    TEST_ASSERT_EQUAL_INT(-1, arquivo_abrir(&a, NULL, FORMATO_ORIGEM_NORMAL));
    TEST_ASSERT_EQUAL_INT(-1, arquivo_abrir(&a, "2026-08-01", NULL));
}

/*
 * O `.parcial` existe DE VERDADE mas o stat dele erra: "nao se sabe" nao e
 * "nao existe" nem "existe". A recusa e o que impede o arquivo_abrir de seguir
 * com um estado que ninguem confirmou — e este e o unico teste da suite que
 * junta um arquivo real a um stat que mente, que e o que separa este guard do
 * `!ha_parcial` logo a seguir.
 *
 * Precisa do diretorio de verdade porque o criar() escreve nele; o stub so
 * intercepta o `stat`, nunca o `fopen`.
 */
void test_abrir_recusa_parcial_com_estado_desconhecido(void) {
    criar_dir_teste();
    remove(BASE ".parcial");

    /* Primeiro uma abertura normal, so para haver um `.parcial` legitimo. */
    arquivo_t a = modelo();
    preencher_ids(&a);
    stub_reset();
    TEST_ASSERT_EQUAL_INT(0, arquivo_abrir(&a, "2026-08-01", FORMATO_ORIGEM_NORMAL));
    TEST_ASSERT_EQUAL_INT(0, arquivo_fechar(&a));

    /* Agora o cartao passa a errar SO nesse caminho. */
    arquivo_t b = modelo();
    preencher_ids(&b);
    stub_reset();
    stub_ilegivel_um(BASE ".parcial");
    TEST_ASSERT_EQUAL_INT(-1, arquivo_abrir(&b, "2026-08-01", FORMATO_ORIGEM_NORMAL));
    TEST_ASSERT_NULL(b.f);

    remove(BASE ".parcial");
}

/* Sem parte livre nao se abre nada — e -1, nao um silencio. Este e o unico
 * ramo do arquivo_abrir que se alcanca sem tocar no sistema de arquivos, e por
 * isso vive aqui e nao no test_arquivo_cauda. */
void test_abrir_recusa_quando_nao_ha_parte_livre(void) {
    arquivo_t a = modelo();
    char parcial[CAMINHO_MAX], txt[CAMINHO_MAX];
    stub_reset();
    for (unsigned p = 1; p <= ARQUIVO_PARTES_MAX; p++) {
        TEST_ASSERT_EQUAL_INT(0, montar_caminhos(&a, "2026-08-01", p, parcial, txt));
        stub_marcar(txt);
    }
    TEST_ASSERT_EQUAL_INT(-1, arquivo_abrir(&a, "2026-08-01", FORMATO_ORIGEM_NORMAL));
}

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
    RUN_TEST(test_proxima_parte_e_1_quando_o_dia_esta_vazio);
    RUN_TEST(test_proxima_parte_salta_as_ja_seladas);
    RUN_TEST(test_proxima_parte_nao_salta_um_parcial_aberto);
    RUN_TEST(test_proxima_parte_e_a_primeira_livre_e_nao_a_maior);
    RUN_TEST(test_proxima_parte_e_zero_com_o_dia_todo_selado);
    RUN_TEST(test_proxima_parte_e_zero_quando_o_diretorio_nao_se_le);
    RUN_TEST(test_proxima_parte_e_zero_se_uma_parte_so_nao_se_le);
    RUN_TEST(test_proxima_parte_chega_ao_teto);
    RUN_TEST(test_proxima_parte_e_zero_com_data_invalida);
    RUN_TEST(test_dia_tem_selado_ve_o_txt_da_parte1);
    RUN_TEST(test_dia_vazio_nao_tem_selado);
    RUN_TEST(test_parcial_aberto_nao_conta_como_selado);
    RUN_TEST(test_cartao_ilegivel_nao_conta_como_selado);
    RUN_TEST(test_dia_tem_selado_com_data_invalida_e_zero);
    RUN_TEST(test_dia_tem_selado_recusa_ponteiros_nulos);
    RUN_TEST(test_abrir_recusa_ponteiros_nulos);
    RUN_TEST(test_abrir_recusa_parcial_com_estado_desconhecido);
    RUN_TEST(test_abrir_recusa_quando_nao_ha_parte_livre);
    return UNITY_END();
}
