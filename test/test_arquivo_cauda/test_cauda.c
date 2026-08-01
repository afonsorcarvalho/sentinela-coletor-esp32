/*
 * Maquina de estados da reparacao de cauda, NO HOST.
 *
 * O `arquivo.c` corria so na placa, e a revisao da T8 encontrou la tres
 * defeitos criticos — rodape dobrado dentro do cabecalho canonico, `.parcial`
 * rasgado a meio da criacao dado como saudavel, e `.parcial` de zero bytes
 * irrecuperavel para sempre. Todos os tres se reproduzem AQUI, em segundos, e
 * nenhum precisava de placa. A suite de alvo fica com o que so o alvo tem: SPI,
 * FatFs e o assinador de verdade.
 *
 * AO CONTRARIO da test_target_arquivo, estes testes sao INDEPENDENTES: o setUp
 * limpa o directorio. La a sequencia e o que se esta a provar; aqui nao.
 *
 * O que esta stubbed e so o que o host nao tem: as duas entradas do assinador,
 * o armazenamento_montado() e o esp_log.h (test/stubs_host/). A logica em teste
 * e o codigo tal como e enviado, sem uma linha alterada.
 */
#include <stdio.h>
#include <string.h>
#include <unity.h>

#if defined(_WIN32)
#include <direct.h>
#define criar_dir(p) _mkdir(p)
#else
#include <sys/stat.h>
#define criar_dir(p) mkdir(p, 0777)
#endif

#include "armazenamento/arquivo.h"
#include "armazenamento/sd.h"
#include "contrato/formato.h"
#include "crypto/assinador.h"

/*
 * O que o alvo fornece e o host nao. Tem de estar declarado ANTES do #include
 * do .c la em baixo, porque o arquivo.c chama-os.
 */
int assinador_fingerprint(char *saida) { strcpy(saida, "AA:BB:CC:DD"); return 0; }
int assinador_assinar_hash(const char *hash_hex, char *sig_b64, size_t max) {
    if (!hash_hex || !sig_b64 || strlen(hash_hex) != 64 || max < 16) return -1;
    snprintf(sig_b64, max, "SIG%.16s", hash_hex);
    return 0;
}
int armazenamento_montado(void) { return 1; }

/*
 * #include do .c e nao build_src_filter: o filtro do env:native vale para TODOS
 * os testes, e os outros doze nao tem como resolver estes tres simbolos. Assim
 * o arquivo.c e compilado so aqui, na mesma unidade dos stubs, e nenhum outro
 * teste muda. O codigo em teste continua a ser o que e enviado, sem uma linha
 * alterada.
 */
#include "host_posix.h"          /* o fsync que o CRT da Microsoft nao tem */
#include "armazenamento/arquivo.c"

#define DIR_T "./sdcard_teste"
#define DATA  "2026-07-27"
#define P_L   DIR_T "/" DATA "_HUB-TEST-01-COL-TEST-01_leituras.parcial"
#define T_L   DIR_T "/" DATA "_HUB-TEST-01-COL-TEST-01_leituras.txt"
#define P_A   DIR_T "/" DATA "_HUB-TEST-01-COL-TEST-01_alarmes.parcial"
#define T_A   DIR_T "/" DATA "_HUB-TEST-01-COL-TEST-01_alarmes.txt"

void setUp(void) {
    criar_dir(DIR_T);
    remove(P_L); remove(T_L); remove(P_A); remove(T_A);
    remove(P_L ".corrompido"); remove(P_A ".corrompido");
}
void tearDown(void) {}

static arquivo_t novo(int tipo) {
    arquivo_t a;
    memset(&a, 0, sizeof a);
    strcpy(a.coletor_id, "COL-TEST-01");
    strcpy(a.hub_id, "HUB-TEST-01");
    strcpy(a.cliente_id, "CLI-000123");
    strcpy(a.site_id, "SITE-0001");
    strcpy(a.firmware, "0.1.0");
    strcpy(a.tz_offset, "-03:00");
    a.tipo = tipo;
    return a;
}

/* "wb"/"rb" em todo o lado: no host o modo de texto traduz \n <-> \r\n e
 * falsearia tanto os offsets como o proprio teste do '\r'. */
static void escrever(const char *p, const char *s) {
    FILE *f = fopen(p, "wb");
    TEST_ASSERT_NOT_NULL(f);
    if (*s) TEST_ASSERT_EQUAL_UINT(strlen(s), fwrite(s, 1, strlen(s), f));
    fclose(f);
}

static long ler(const char *p, char *out, size_t max) {
    memset(out, 0, max);
    FILE *f = fopen(p, "rb");
    if (!f) return -1;
    long n = (long)fread(out, 1, max - 1, f);
    fclose(f);
    return n;
}

static void cabecalho_de(int tipo, const char *data, char *out, size_t max) {
    TEST_ASSERT_GREATER_THAN_INT(0, formato_montar_cabecalho(
        out, max, tipo ? "alarmes" : "leituras", "COL-TEST-01", "HUB-TEST-01",
        "AA:BB:CC:DD", data, "-03:00", "0.1.0", "CLI-000123", "SITE-0001",
        1, 1, NULL, "normal"));
}

static void cabecalho(int tipo, char *out, size_t max) {
    cabecalho_de(tipo, DATA, out, max);
}

/* Uma linha de corpo valida encadeada a partir de `h`, que avanca. */
static void linha_boa(char *dst, size_t max, char *h, unsigned seq, const char *ts) {
    char sem_sig[FORMATO_LINHA_MAX], novo_h[FORMATO_HASH_HEX], sig[ASSINADOR_SIG_B64_MAX];
    TEST_ASSERT_GREATER_THAN_INT(0, formato_linha_leitura(
        sem_sig, sizeof sem_sig, h, seq, ts, "SNR-01", "AREA-01", "temperatura",
        19.8, "C", "4-20ma", "ok", 3, 0.965, -0.12, novo_h));
    assinador_assinar_hash(novo_h, sig, sizeof sig);
    snprintf(dst, max, "%s|%s\n", sem_sig, sig);
    strcpy(h, novo_h);
}

/* cab + hdr_sig + `n` linhas boas. Devolve a semente em `seed` e o ultimo elo
 * em `fim`. */
static void montar_parcial_em(const char *caminho, int tipo, const char *data,
                              unsigned n, char *seed, char *fim) {
    char cab[1024], corpo[4096] = {0}, linha[1024], h[FORMATO_HASH_HEX];
    cabecalho_de(tipo, data, cab, sizeof cab);
    formato_hash_seed(cab, seed);
    strcpy(h, seed);
    snprintf(corpo, sizeof corpo, "%s# hdr_sig: SIGDOCABECALHO\n", cab);
    for (unsigned i = 1; i <= n; i++) {
        linha_boa(linha, sizeof linha, h, i, "2026-07-27T08:00:00-03:00");
        strncat(corpo, linha, sizeof corpo - strlen(corpo) - 1);
    }
    escrever(caminho, corpo);
    strcpy(fim, h);
}

static void montar_parcial(const char *caminho, int tipo, unsigned n,
                           char *seed, char *fim) {
    montar_parcial_em(caminho, tipo, DATA, n, seed, fim);
}

/* ---------------------------------------------------------------- saudavel */

void test_saudavel_retoma_sem_truncar(void) {
    char seed[FORMATO_HASH_HEX], fim[FORMATO_HASH_HEX], buf[8192];
    montar_parcial(P_L, 0, 2, seed, fim);
    long antes = ler(P_L, buf, sizeof buf);

    char h[FORMATO_HASH_HEX]; unsigned seq = 0, desc = 0;
    TEST_ASSERT_EQUAL_INT(0, arquivo_reparar_cauda(P_L, h, &seq, &desc));
    TEST_ASSERT_EQUAL_STRING(fim, h);
    TEST_ASSERT_EQUAL_UINT(3, seq);
    TEST_ASSERT_EQUAL_UINT(0, desc);
    TEST_ASSERT_EQUAL_INT(antes, ler(P_L, buf, sizeof buf));
}

void test_reparo_nao_come_cauda_boa(void) {
    char seed[FORMATO_HASH_HEX], fim[FORMATO_HASH_HEX], buf[8192];
    montar_parcial(P_L, 0, 2, seed, fim);
    FILE *f = fopen(P_L, "ab");
    fputs("99|LIXO|SEM|HASH|VALIDO\n", f);
    fclose(f);

    char h[FORMATO_HASH_HEX]; unsigned seq = 0, desc = 0;
    TEST_ASSERT_EQUAL_INT(0, arquivo_reparar_cauda(P_L, h, &seq, &desc));
    TEST_ASSERT_EQUAL_UINT(1, desc);
    TEST_ASSERT_EQUAL_UINT(3, seq);
    TEST_ASSERT_EQUAL_STRING(fim, h);
    ler(P_L, buf, sizeof buf);
    TEST_ASSERT_NULL(strstr(buf, "LIXO"));
    TEST_ASSERT_NOT_NULL(strstr(buf, "|SNR-01|"));
}

/* ------------------------------------------------- C1: rodape no cabecalho */

/*
 * Com zero linhas de corpo nada assinalava o fim do cabecalho, portanto as tres
 * linhas '#' do rodape entravam no cabecalho CANONICO e envenenavam a semente.
 * Sem queda de energia nenhuma: e o arquivo de alarmes sem eventos, que o
 * contrato manda selar todos os dias.
 */
void test_rodape_nao_entra_no_cabecalho_canonico(void) {
    char cab[1024], ficheiro[2048], seed[FORMATO_HASH_HEX];
    cabecalho(1, cab, sizeof cab);
    formato_hash_seed(cab, seed);
    snprintf(ficheiro, sizeof ficheiro,
             "%s# hdr_sig: SIGDOCABECALHO\n"
             "# total_eventos: 0\n# hash_final: %s\n# assinatura: SIGFINAL\n",
             cab, seed);
    escrever(P_A, ficheiro);

    char h[FORMATO_HASH_HEX]; unsigned seq = 0, desc = 0;
    TEST_ASSERT_EQUAL_INT(0, arquivo_reparar_cauda(P_A, h, &seq, &desc));
    TEST_ASSERT_EQUAL_STRING(seed, h);      /* a semente e do cabecalho, so */
    TEST_ASSERT_EQUAL_UINT(1, seq);
    TEST_ASSERT_EQUAL_UINT(3, desc);        /* as tres linhas do rodape */

    char buf[2048];
    ler(P_A, buf, sizeof buf);
    TEST_ASSERT_NULL(strstr(buf, "hash_final"));
}

/*
 * O sintoma que isso produzia: `arquivo_selar` so limpa `data_atual` em
 * sucesso, portanto um chamador que repete depois de o rename falhar empilhava
 * rodapes, cada um com o hash_final calculado por cima dos anteriores.
 */
void test_selar_repetido_nao_empilha_rodapes(void) {
    char cab[1024], ficheiro[2048], seed[FORMATO_HASH_HEX];
    cabecalho(1, cab, sizeof cab);
    formato_hash_seed(cab, seed);
    snprintf(ficheiro, sizeof ficheiro, "%s# hdr_sig: SIGDOCABECALHO\n", cab);
    escrever(P_A, ficheiro);
    escrever(T_A, "ja selado\n");   /* faz o rename falhar */

    arquivo_t a = novo(1);
    memcpy(a.data_atual, DATA, sizeof DATA);

    long tamanhos[3];
    char buf[4096];
    for (int i = 0; i < 3; i++) {
        TEST_ASSERT_NOT_EQUAL_INT(0, arquivo_selar(&a));   /* rename falha */
        tamanhos[i] = ler(P_A, buf, sizeof buf);
    }
    TEST_ASSERT_EQUAL_INT(tamanhos[0], tamanhos[1]);
    TEST_ASSERT_EQUAL_INT(tamanhos[0], tamanhos[2]);

    const char *p = strstr(buf, "# hash_final:");
    TEST_ASSERT_NOT_NULL(p);
    TEST_ASSERT_NULL(strstr(p + 1, "# hash_final:"));   /* um rodape, nao tres */
}

/* -------------------------------------- C2/C3: `.parcial` rasgado ou vazio */

void test_parcial_sem_hdr_sig_e_recusado(void) {
    escrever(P_L, "# schema_version: 3\n# tipo_arquivo: leituras\n# cliente_id: CLI");
    char h[FORMATO_HASH_HEX]; unsigned seq = 0, desc = 0;
    TEST_ASSERT_EQUAL_INT(ARQUIVO_ERRO_SEM_CABECALHO,
                          arquivo_reparar_cauda(P_L, h, &seq, &desc));
}

void test_hdr_sig_truncado_e_recusado(void) {
    char cab[1024], ficheiro[2048];
    cabecalho(0, cab, sizeof cab);
    snprintf(ficheiro, sizeof ficheiro, "%s# hdr_sig: SIGDOCA", cab);  /* sem '\n' */
    escrever(P_L, ficheiro);
    char h[FORMATO_HASH_HEX]; unsigned seq = 0, desc = 0;
    TEST_ASSERT_EQUAL_INT(ARQUIVO_ERRO_SEM_CABECALHO,
                          arquivo_reparar_cauda(P_L, h, &seq, &desc));
}

void test_parcial_vazio_e_recusado(void) {
    escrever(P_L, "");
    char h[FORMATO_HASH_HEX]; unsigned seq = 0, desc = 0;
    TEST_ASSERT_EQUAL_INT(ARQUIVO_ERRO_SEM_CABECALHO,
                          arquivo_reparar_cauda(P_L, h, &seq, &desc));
}

/*
 * Recriar um `.parcial` sem cabecalho completo e SEGURO e obrigatorio:
 * arquivo_abrir so devolve depois de o hdr_sig estar no cartao, portanto um
 * ficheiro sem ele nao pode conter nenhuma linha verificavel. Deixa-lo la
 * bloqueava o dia inteiro (o ficheiro de zero bytes) ou, pior, semeava a cadeia
 * sobre um cabecalho que nao existe.
 */
void test_abrir_recria_parcial_sem_cabecalho_completo(void) {
    char cab[1024], meio[2048];
    cabecalho(0, cab, sizeof cab);
    snprintf(meio, sizeof meio, "%s# hdr_sig: SIGDOCA", cab);
    const char *rasgados[] = { "", "# schema_version: 3\n# tipo_arquivo: le", meio };

    for (unsigned i = 0; i < sizeof rasgados / sizeof rasgados[0]; i++) {
        remove(P_L);
        escrever(P_L, rasgados[i]);

        arquivo_t a = novo(0);
        TEST_ASSERT_EQUAL_INT(0, arquivo_abrir(&a, DATA));
        TEST_ASSERT_EQUAL_UINT(1, a.seq);

        char linha[FORMATO_LINHA_MAX], hash[FORMATO_HASH_HEX];
        formato_linha_leitura(linha, sizeof linha, a.hash, a.seq,
                              "2026-07-27T08:00:00-03:00", "SNR-01", "AREA-01",
                              "temperatura", 19.8, "C", "4-20ma", "ok", 3,
                              0.965, -0.12, hash);
        TEST_ASSERT_EQUAL_INT(0, arquivo_registrar_linha(&a, linha, hash));
        TEST_ASSERT_EQUAL_INT(0, arquivo_fechar(&a));

        /* E o ficheiro relido tem de ser coerente: uma linha, cadeia intacta. */
        char h[FORMATO_HASH_HEX]; unsigned seq = 0, desc = 0;
        TEST_ASSERT_EQUAL_INT(0, arquivo_reparar_cauda(P_L, h, &seq, &desc));
        TEST_ASSERT_EQUAL_UINT(2, seq);
        TEST_ASSERT_EQUAL_UINT(0, desc);
        TEST_ASSERT_EQUAL_STRING(hash, h);
    }
}

/* ------------------------------------------------------ codigos de retorno */

void test_txt_selado_devolve_codigo_proprio(void) {
    escrever(T_L, "ja selado\n");
    arquivo_t a = novo(0);
    /* -2 e nao -1: quem trata a viragem do dia precisa de distinguir "ja esta
     * selado, seguir em frente" de "o cartao esta partido". */
    TEST_ASSERT_EQUAL_INT(ARQUIVO_JA_SELADO, arquivo_abrir(&a, DATA));
}

void test_segmento_de_caminho_invalido_e_recusado(void) {
    static const char *MAUS[] = { "", ".", "..", "a/b", "a\\b", "a:b" };
    for (unsigned i = 0; i < sizeof MAUS / sizeof MAUS[0]; i++) {
        arquivo_t a = novo(0);
        snprintf(a.hub_id, sizeof a.hub_id, "%s", MAUS[i]);
        TEST_ASSERT_EQUAL_INT(-1, arquivo_abrir(&a, DATA));
    }
    /* E a data tem de ter exactamente 10 caracteres. */
    arquivo_t a = novo(0);
    TEST_ASSERT_EQUAL_INT(-1, arquivo_abrir(&a, "2026-7-27"));
    TEST_ASSERT_EQUAL_INT(-1, arquivo_abrir(&a, "../../etc"));
}

/* --------------------------------------------------- variantes de cauda ma */

/* Um '\r' antes do '\n' passava com a linha a ser dada por boa: o caractere
 * pegava-se ao campo `sig` e o servidor recusava a linha. */
void test_crlf_no_corpo_e_cauda_invalida(void) {
    char seed[FORMATO_HASH_HEX], fim[FORMATO_HASH_HEX], linha[1024], h[FORMATO_HASH_HEX];
    montar_parcial(P_L, 0, 1, seed, fim);
    strcpy(h, fim);
    linha_boa(linha, sizeof linha, h, 2, "2026-07-27T08:00:30-03:00");
    linha[strlen(linha) - 1] = '\0';
    FILE *f = fopen(P_L, "ab");
    fprintf(f, "%s\r\n", linha);
    fclose(f);

    unsigned seq = 0, desc = 0;
    TEST_ASSERT_EQUAL_INT(0, arquivo_reparar_cauda(P_L, h, &seq, &desc));
    TEST_ASSERT_EQUAL_UINT(2, seq);        /* a linha com '\r' NAO conta */
    TEST_ASSERT_EQUAL_UINT(1, desc);
    TEST_ASSERT_EQUAL_STRING(fim, h);
}

void test_comentario_depois_do_corpo_e_cauda(void) {
    char seed[FORMATO_HASH_HEX], fim[FORMATO_HASH_HEX], buf[8192];
    montar_parcial(P_L, 0, 1, seed, fim);
    FILE *f = fopen(P_L, "ab");
    fputs("# total_linhas: 1\n", f);
    fclose(f);

    char h[FORMATO_HASH_HEX]; unsigned seq = 0, desc = 0;
    TEST_ASSERT_EQUAL_INT(0, arquivo_reparar_cauda(P_L, h, &seq, &desc));
    TEST_ASSERT_EQUAL_UINT(2, seq);
    TEST_ASSERT_EQUAL_UINT(1, desc);
    TEST_ASSERT_EQUAL_STRING(fim, h);
    ler(P_L, buf, sizeof buf);
    TEST_ASSERT_NULL(strstr(buf, "total_linhas"));
}

void test_conta_todas_as_linhas_descartadas(void) {
    char seed[FORMATO_HASH_HEX], fim[FORMATO_HASH_HEX];
    montar_parcial(P_L, 0, 1, seed, fim);
    FILE *f = fopen(P_L, "ab");
    fputs("lixo um\nlixo dois\nlixo tres sem newline", f);
    fclose(f);

    char h[FORMATO_HASH_HEX]; unsigned seq = 0, desc = 0;
    TEST_ASSERT_EQUAL_INT(0, arquivo_reparar_cauda(P_L, h, &seq, &desc));
    TEST_ASSERT_EQUAL_UINT(3, desc);
    TEST_ASSERT_EQUAL_UINT(2, seq);
    TEST_ASSERT_EQUAL_STRING(fim, h);
}

void test_ultima_linha_sem_newline_e_descartada(void) {
    char seed[FORMATO_HASH_HEX], fim[FORMATO_HASH_HEX], linha[1024], h[FORMATO_HASH_HEX];
    montar_parcial(P_L, 0, 1, seed, fim);
    strcpy(h, fim);
    linha_boa(linha, sizeof linha, h, 2, "2026-07-27T08:00:30-03:00");
    linha[strlen(linha) - 1] = '\0';          /* tira o '\n': gravacao rasgada */
    FILE *f = fopen(P_L, "ab");
    fputs(linha, f);
    fclose(f);

    unsigned seq = 0, desc = 0;
    TEST_ASSERT_EQUAL_INT(0, arquivo_reparar_cauda(P_L, h, &seq, &desc));
    TEST_ASSERT_EQUAL_UINT(2, seq);
    TEST_ASSERT_EQUAL_UINT(1, desc);
    TEST_ASSERT_EQUAL_STRING(fim, h);
}

/* ------------------------------------------- cauda ma NAO e cabecalho mau */

/*
 * Um '\r' num campo do CABECALHO nao pode custar o dia.
 *
 * O formato_montar_cabecalho so valida os QUATRO ids; `firmware_version`,
 * `timezone_offset`, `data_referencia` e o fingerprint entram sem verificacao,
 * e a T11 vai enche-los a partir do Odoo. Um '\r' num deles fica DENTRO da
 * regiao hasheada dos dois lados — o criar() semeou sobre esses bytes e a
 * reparacao reconstroi esses mesmos bytes — portanto a cadeia esta intacta e
 * nao ha nada a salvar recusando o ficheiro. Recusa-lo so deitava fora prova
 * boa, e outra vez a cada reabertura, porque o criar() reescreve o mesmo '\r'.
 *
 * A regra continua a valer para o CORPO, onde o '\r' se pega ao campo `sig` e
 * o servidor recusa a linha: ver test_crlf_no_corpo_e_cauda_invalida.
 */
void test_cr_no_cabecalho_nao_apaga_o_dia(void) {
    char linha[FORMATO_LINHA_MAX], hash[FORMATO_HASH_HEX], buf[8192];
    arquivo_t a = novo(0);
    strcpy(a.firmware, "0.1.0\r");
    TEST_ASSERT_EQUAL_INT(0, arquivo_abrir(&a, DATA));
    for (unsigned i = 1; i <= 3; i++) {
        TEST_ASSERT_GREATER_THAN_INT(0, formato_linha_leitura(
            linha, sizeof linha, a.hash, a.seq, "2026-07-27T08:00:00-03:00",
            "SNR-01", "AREA-01", "temperatura", 19.8, "C", "4-20ma", "ok", 3,
            0.965, -0.12, hash));
        TEST_ASSERT_EQUAL_INT(0, arquivo_registrar_linha(&a, linha, hash));
    }
    TEST_ASSERT_EQUAL_INT(0, arquivo_fechar(&a));
    long antes = ler(P_L, buf, sizeof buf);

    /* Reboot: outro struct, o mesmo dia. */
    arquivo_t b = novo(0);
    strcpy(b.firmware, "0.1.0\r");
    TEST_ASSERT_EQUAL_INT(0, arquivo_abrir(&b, DATA));
    TEST_ASSERT_EQUAL_UINT(4, b.seq);            /* as 3 leituras continuam contadas */
    TEST_ASSERT_EQUAL_STRING(hash, b.hash);      /* e a cadeia continua nelas */
    TEST_ASSERT_EQUAL_INT(0, arquivo_fechar(&b));
    TEST_ASSERT_EQUAL_INT(antes, ler(P_L, buf, sizeof buf));
}

/*
 * Um cabecalho que nao da MESMO para ler (um byte trocado no '#' da primeira
 * linha) e irrecuperavel: sem hdr_sig nao ha semente. Mas irrecuperavel nao e
 * o mesmo que descartavel — este modulo nao pode apagar um ficheiro que nao
 * consegue provar que nao vale nada. Poe-se de parte e comeca-se um novo.
 */
void test_cabecalho_ilegivel_e_posto_de_parte_nao_apagado(void) {
    char seed[FORMATO_HASH_HEX], fim[FORMATO_HASH_HEX], buf[8192], guardado[8192];
    montar_parcial(P_L, 0, 1, seed, fim);
    long antes = ler(P_L, buf, sizeof buf);
    buf[0] = 'X';
    escrever(P_L, buf);

    arquivo_t a = novo(0);
    TEST_ASSERT_EQUAL_INT(0, arquivo_abrir(&a, DATA));   /* o dia arranca de novo */
    TEST_ASSERT_EQUAL_UINT(1, a.seq);
    TEST_ASSERT_EQUAL_INT(0, arquivo_fechar(&a));

    TEST_ASSERT_EQUAL_INT(antes, ler(P_L ".corrompido", guardado, sizeof guardado));
    TEST_ASSERT_NOT_NULL(strstr(guardado, "|SNR-01|"));
}

/* ------------------------------------------------- varredura de orfaos --- */

#define ONTEM  "2026-07-26"
#define O_L    DIR_T "/" ONTEM "_HUB-TEST-01-COL-TEST-01_leituras.parcial"
#define O_LT   DIR_T "/" ONTEM "_HUB-TEST-01-COL-TEST-01_leituras.txt"
#define O_A    DIR_T "/" ONTEM "_HUB-TEST-01-COL-TEST-01_alarmes.parcial"
#define O_AT   DIR_T "/" ONTEM "_HUB-TEST-01-COL-TEST-01_alarmes.txt"
/* Mesmo dia, mesmo hub, OUTRO coletor: esta no cartao mas nao e nosso. */
#define O_X    DIR_T "/" ONTEM "_HUB-TEST-01-COL-VIZINHO_leituras.parcial"

static int existe_ficheiro(const char *p) {
    FILE *f = fopen(p, "rb");
    if (!f) return 0;
    fclose(f);
    return 1;
}

/*
 * Uma queda de energia deixa o dia por selar, e nada mais no sistema volta a
 * tocar-lhe: o `.parcial` diz ao Pi para nao o levar. Sem esta varredura o dia
 * fica preso no cartao para sempre.
 *
 * As tres coisas que este teste prova sao as tres que se podem partir sozinhas:
 * selar o que ficou para tras, NAO selar o dia que ainda esta a ser escrito
 * (isso apagava a coleta do proprio dia — o arquivo_abrir passaria a devolver
 * ARQUIVO_JA_SELADO ate a meia-noite), e nao tocar no ficheiro de outro coletor
 * que esteja no mesmo cartao.
 */
void test_varredura_sela_orfaos_e_poupa_hoje_e_os_alheios(void) {
    remove(O_L); remove(O_LT); remove(O_A); remove(O_AT); remove(O_X);

    char seed[FORMATO_HASH_HEX], fim[FORMATO_HASH_HEX], buf[8192];
    montar_parcial_em(O_L, 0, ONTEM, 2, seed, fim);
    montar_parcial_em(O_A, 1, ONTEM, 0, seed, fim);   /* alarmes sem eventos */
    montar_parcial_em(P_L, 0, DATA, 1, seed, fim);    /* o dia de hoje, em curso */
    escrever(O_X, "nao e nosso\n");

    arquivo_t modelo = novo(0);
    TEST_ASSERT_EQUAL_INT(2, arquivo_selar_orfaos(&modelo, DATA));

    /* Ontem: selado, com o rodape certo para cada tipo. */
    TEST_ASSERT_EQUAL_INT(0, existe_ficheiro(O_L));
    TEST_ASSERT_EQUAL_INT(0, existe_ficheiro(O_A));
    TEST_ASSERT_GREATER_THAN_INT(0, ler(O_LT, buf, sizeof buf));
    TEST_ASSERT_NOT_NULL(strstr(buf, "\n# total_linhas: 2\n"));
    TEST_ASSERT_GREATER_THAN_INT(0, ler(O_AT, buf, sizeof buf));
    TEST_ASSERT_NOT_NULL(strstr(buf, "\n# total_eventos: 0\n"));

    /* Hoje: intocado. */
    TEST_ASSERT_EQUAL_INT(1, existe_ficheiro(P_L));
    TEST_ASSERT_EQUAL_INT(0, existe_ficheiro(T_L));

    /* Do vizinho: intocado, e nao conta. */
    TEST_ASSERT_EQUAL_INT(1, existe_ficheiro(O_X));

    /* Idempotente: uma segunda passagem nao tem nada para fazer. */
    TEST_ASSERT_EQUAL_INT(0, arquivo_selar_orfaos(&modelo, DATA));

    remove(O_LT); remove(O_AT); remove(O_X);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_saudavel_retoma_sem_truncar);
    RUN_TEST(test_reparo_nao_come_cauda_boa);
    RUN_TEST(test_rodape_nao_entra_no_cabecalho_canonico);
    RUN_TEST(test_selar_repetido_nao_empilha_rodapes);
    RUN_TEST(test_parcial_sem_hdr_sig_e_recusado);
    RUN_TEST(test_hdr_sig_truncado_e_recusado);
    RUN_TEST(test_parcial_vazio_e_recusado);
    RUN_TEST(test_abrir_recria_parcial_sem_cabecalho_completo);
    RUN_TEST(test_txt_selado_devolve_codigo_proprio);
    RUN_TEST(test_segmento_de_caminho_invalido_e_recusado);
    RUN_TEST(test_crlf_no_corpo_e_cauda_invalida);
    RUN_TEST(test_comentario_depois_do_corpo_e_cauda);
    RUN_TEST(test_conta_todas_as_linhas_descartadas);
    RUN_TEST(test_ultima_linha_sem_newline_e_descartada);
    RUN_TEST(test_cr_no_cabecalho_nao_apaga_o_dia);
    RUN_TEST(test_cabecalho_ilegivel_e_posto_de_parte_nao_apagado);
    RUN_TEST(test_varredura_sela_orfaos_e_poupa_hoje_e_os_alheios);
    return UNITY_END();
}
