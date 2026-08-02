/*
 * eventos.c NO HOST, seguindo o mesmo padrao do test_arquivo_cauda: o .c
 * entra por #include direto (nao pelo build_src_filter do env:native), na
 * mesma unidade de compilacao dos stubs que ele chama. O build_src_filter
 * vale para TODOS os testes do env, e os outros nao tem como resolver
 * armazenamento_montado, relogio_iso8601 nem esp_timer_get_time.
 *
 * Os tres stubs sao MUTAVEIS pelos testes (variaveis globais, nao valores
 * fixos): e o unico jeito de alcancar o guard "sem cartao" e as duas pernas
 * do guard da hora sem duplicar o eventos.c inteiro por cenario.
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unity.h>

#if defined(_WIN32)
#include <direct.h>
#define criar_dir_teste() _mkdir(SD_PONTO_MONTAGEM)
#else
#include <sys/types.h>
#define criar_dir_teste() mkdir(SD_PONTO_MONTAGEM, 0777)
#endif

#include "armazenamento/sd.h"
#include "rede/relogio.h"

/* --- o mundo de mentira que o eventos.c chama --- */

static int g_montado = 1;
int armazenamento_montado(void) { return g_montado; }

static int g_relogio_valido = 1;
static const char *g_relogio_iso = "2026-08-01T08:00:00-03:00"; /* 25 chars */
int relogio_iso8601(char *saida, size_t n) {
    if (!g_relogio_valido) return -1;
    snprintf(saida, n, "%s", g_relogio_iso);
    return 0;
}

static long long g_uptime_ms = 123456;
int64_t esp_timer_get_time(void) { return g_uptime_ms * 1000; }

/*
 * Guard: o `if (!f) return;` do fopen de ANEXAR ("ab"), dentro de
 * eventos_registrar — distinto do fopen de LEITURA ("rb") do
 * rodar_se_preciso, que e o outro guard acima.
 *
 * A primeira tentativa disto usava um arquivo so-leitura para forcar o
 * fopen("ab") a falhar de verdade, e conferia se o TAMANHO do .log ficava
 * igual antes/depois. Nao sobreviveu ao proprio teste de mutacao: ao apagar
 * o guard C (o `n < EVENTOS_TECTO_BYTES`), o rodar_se_preciso passa a rodar
 * SEMPRE que o arquivo existe — RENOMEIA o .log para .1 ANTES do fopen("ab")
 * sequer correr, o que muda o tamanho observado nesse caminho tambem. Dois
 * guards, uma so prova — exatamente o que a revisao pede para nao deixar
 * passar.
 *
 * Como o `fprintf`/`fputc`/`fclose` deste UCRT sao gentis com um FILE* nulo
 * (devolvem -1 em vez de rebentar — verificado a mao), o tamanho do arquivo
 * nao distingue guard presente de guard ausente aqui: nos dois casos nada e
 * escrito. A prova certa e por CHAMADA, no mesmo espirito do stub_stat do
 * test_arquivo_partes, aplicada ao PRIMEIRO ponto de escrita depois do guard
 * — se ele e chamado com um ponteiro nulo, o guard nao rodou.
 */
static int g_forcar_falha_no_anexar;
static FILE *stub_fopen(const char *caminho, const char *modo) {
    if (g_forcar_falha_no_anexar && strcmp(modo, "ab") == 0) return NULL;
    return fopen(caminho, modo);
}
#define fopen(caminho, modo) stub_fopen((caminho), (modo))

static int g_fprintf_com_nulo;
static int stub_fprintf(FILE *f, const char *fmt, ...) {
    if (!f) g_fprintf_com_nulo = 1;
    va_list ap;
    va_start(ap, fmt);
    int r = vfprintf(f, fmt, ap);
    va_end(ap);
    return r;
}
#define fprintf(f, ...) stub_fprintf((f), __VA_ARGS__)

/* host_posix.h nao e preciso aqui: o eventos.c so usa stat/fopen/fclose/
 * remove/rename/fprintf/vfprintf, tudo CRT puro em qualquer host. */
#include "armazenamento/eventos.c"

void setUp(void) {
    criar_dir_teste();
    g_montado = 1;
    g_relogio_valido = 1;
    g_forcar_falha_no_anexar = 0;
    g_fprintf_com_nulo = 0;
    remove(EVENTOS_CAMINHO);
    remove(EVENTOS_CAMINHO ".1");
}
void tearDown(void) {
    remove(EVENTOS_CAMINHO);
    remove(EVENTOS_CAMINHO ".1");
}

static long tamanho(const char *caminho) {
    FILE *f = fopen(caminho, "rb");
    if (!f) return -1;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fclose(f);
    return n;
}

/* Le o arquivo inteiro para um buffer malloc'd com NUL no fim. Devolve NULL
 * se nao existir; quem chama e dono do free(). */
static char *ler(const char *caminho) {
    long n = tamanho(caminho);
    if (n < 0) return NULL;
    char *buf = malloc((size_t)n + 1);
    TEST_ASSERT_NOT_NULL(buf);
    FILE *f = fopen(caminho, "rb");
    TEST_ASSERT_NOT_NULL(f);
    size_t lido = fread(buf, 1, (size_t)n, f);
    fclose(f);
    buf[lido] = '\0';
    return buf;
}

void test_registra_uma_linha_com_o_texto(void) {
    eventos_registrar("dia %s ja selado; abriu parte %u", "2026-08-01", 2u);
    char buf[256];
    FILE *f = fopen(EVENTOS_CAMINHO, "rb");
    TEST_ASSERT_NOT_NULL(f);
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = '\0';
    TEST_ASSERT_NOT_NULL(strstr(buf, "dia 2026-08-01 ja selado; abriu parte 2"));
    TEST_ASSERT_EQUAL_CHAR('\n', buf[n - 1]);
}

/* Guard: !armazenamento_montado(). Sem este guard a linha seria escrita na
 * mesma; com ele, nada toca no cartao — nem sequer o rodar_se_preciso corre. */
void test_sem_cartao_nao_escreve_nada(void) {
    g_montado = 0;
    eventos_registrar("nao deveria existir");
    TEST_ASSERT_EQUAL_INT(-1, tamanho(EVENTOS_CAMINHO));
}

/* Guard: o ramo "!= 0" de relogio_iso8601 dentro de eventos_registrar. Com
 * hora valida a linha comeca pelo timestamp ISO-8601, nao por "uptime=" —
 * fixa a perna do guard que um `!=` trocado por `==` inverteria. */
void test_com_hora_usa_timestamp_iso8601(void) {
    g_relogio_valido = 1;
    eventos_registrar("evento com hora");
    char *conteudo = ler(EVENTOS_CAMINHO);
    TEST_ASSERT_NOT_NULL(conteudo);
    TEST_ASSERT_EQUAL_INT(0, strncmp(conteudo, "2026-08-01T08:00:00-03:00 | ", 28));
    TEST_ASSERT_NULL(strstr(conteudo, "uptime="));
    free(conteudo);
}

/* Guard: a mesma condicao, perna oposta. Sem hora a linha sai com
 * "uptime=<ms>" e continua sendo uma linha completa (mensagem + '\n') — a
 * falta de hora nao pode apagar o resto da linha. */
void test_sem_hora_usa_uptime(void) {
    g_relogio_valido = 0;
    g_uptime_ms = 987654;
    eventos_registrar("evento sem hora");
    char *conteudo = ler(EVENTOS_CAMINHO);
    TEST_ASSERT_NOT_NULL(conteudo);
    TEST_ASSERT_EQUAL_INT(0, strncmp(conteudo, "uptime=987654ms | ", 18));
    TEST_ASSERT_NOT_NULL(strstr(conteudo, "evento sem hora"));
    size_t n = strlen(conteudo);
    TEST_ASSERT_EQUAL_CHAR('\n', conteudo[n - 1]);
    free(conteudo);
}

/* Guard: o `if (!f) return;` do fopen de ANEXAR, isolado do fopen de LEITURA
 * do rodar_se_preciso e de qualquer mutante do guard C (ver o comentario
 * junto do stub_fprintf). Sem arquivo previo nenhum: assim o guard C nem
 * entra em jogo (so mexe quando ha arquivo para ler), e a unica coisa que
 * pode fazer o fprintf ver um ponteiro nulo e ESTE guard. */
void test_falha_ao_abrir_para_anexar_nao_chama_fprintf_com_nulo(void) {
    g_forcar_falha_no_anexar = 1;
    eventos_registrar("nao deveria aparecer");
    g_forcar_falha_no_anexar = 0;

    TEST_ASSERT_EQUAL_INT(0, g_fprintf_com_nulo);
    TEST_ASSERT_EQUAL_INT(-1, tamanho(EVENTOS_CAMINHO)); /* nada foi criado */
}

/*
 * Guard: rotaciona ANTES de escrever, uma geracao so. Escreve uma marca, enche
 * o arquivo ate ao teto e confere que o .1 tem o CONTEUDO antigo de verdade,
 * nao so tamanho > 0.
 *
 * SEM TESTE, de proposito: a perna `stat(...) != 0` do guard (o arquivo ainda
 * nao existe, no primeiro registro de sempre). Apaga-la nao muda nada de
 * observavel — o `st` fica por preencher, e mesmo que o ramo de rotacao corra,
 * o `remove` e o `rename` de um arquivo que nao existe nao fazem nada. O que
 * ela evita e ler memoria nao inicializada, que nem o ASAN nem o UBSan deste
 * env acusam (era preciso MSan). Fica escrito para ser uma lacuna conhecida.
 */
void test_roda_quando_passa_do_tecto_e_preserva_o_conteudo(void) {
    eventos_registrar("MARCA_INICIAL");
    eventos_registrar("linha pequena, bem abaixo do teto");
    /* Sem isto o guard do teto (`st.st_size < EVENTOS_TECTO_BYTES`) apagado
     * passa despercebido: o rodar_se_preciso passaria a rodar em TODA chamada
     * em que o arquivo ja existe, e a assercao la embaixo, que so olha se
     * ALGUMA rotacao aconteceu, "acertaria" por acidente — matando o guard
     * errado. */
    TEST_ASSERT_EQUAL_INT(-1, tamanho(EVENTOS_CAMINHO ".1"));

    /* Enche ate ao teto de uma vez so: o que se prova aqui e a DECISAO de
     * rodar, nao a capacidade de escrever 2 700 linhas. Pela via das chamadas
     * este teste sozinho custava 31 s dos 80 s da suite, sob ASAN. */
    FILE *g = fopen(EVENTOS_CAMINHO, "ab");
    TEST_ASSERT_NOT_NULL(g);
    char bloco[4096];
    memset(bloco, 'x', sizeof bloco);
    while (tamanho(EVENTOS_CAMINHO) < EVENTOS_TECTO_BYTES) {
        TEST_ASSERT_EQUAL_UINT(sizeof bloco, fwrite(bloco, 1, sizeof bloco, g));
        TEST_ASSERT_EQUAL_INT(0, fflush(g));
    }
    fclose(g);

    eventos_registrar("linha que dispara a rotacao");
    TEST_ASSERT_TRUE(tamanho(EVENTOS_CAMINHO ".1") > 0);
    TEST_ASSERT_TRUE(tamanho(EVENTOS_CAMINHO) <= EVENTOS_TECTO_BYTES);

    char *velho = ler(EVENTOS_CAMINHO ".1");
    TEST_ASSERT_NOT_NULL(velho);
    TEST_ASSERT_NOT_NULL(strstr(velho, "MARCA_INICIAL"));
    free(velho);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_registra_uma_linha_com_o_texto);
    RUN_TEST(test_sem_cartao_nao_escreve_nada);
    RUN_TEST(test_com_hora_usa_timestamp_iso8601);
    RUN_TEST(test_sem_hora_usa_uptime);
    RUN_TEST(test_falha_ao_abrir_para_anexar_nao_chama_fprintf_com_nulo);
    RUN_TEST(test_roda_quando_passa_do_tecto_e_preserva_o_conteudo);
    return UNITY_END();
}
