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
#define remover_dir(p) _rmdir(p)
#else
#include <sys/stat.h>
#include <unistd.h>
#define criar_dir(p) mkdir(p, 0777)
#define remover_dir(p) rmdir(p)
#endif

#include "armazenamento/arquivo.h"
#include "armazenamento/sd.h"
#include "contrato/formato.h"
#include "crypto/assinador.h"

/*
 * O que o alvo fornece e o host nao. Tem de estar declarado ANTES do #include
 * do .c la em baixo, porque o arquivo.c chama-os.
 */
/* Ligavel pelo teste, para exercitar o ramo em que o criar() falha. E o unico
 * jeito de o alcancar: tudo o resto dentro do criar() depende do cartao. */
static int g_falha_fingerprint;

int assinador_fingerprint(char *saida) {
    if (g_falha_fingerprint) return -1;
    strcpy(saida, "AA:BB:CC:DD");
    return 0;
}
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
/* A parte 2 do mesmo dia: `.p2` antes da extensao. */
#define P_L2  DIR_T "/" DATA "_HUB-TEST-01-COL-TEST-01_leituras.p2.parcial"
#define T_L2  DIR_T "/" DATA "_HUB-TEST-01-COL-TEST-01_leituras.p2.txt"

void setUp(void) {
    g_falha_fingerprint = 0;
    criar_dir(DIR_T);
    remove(P_L); remove(T_L); remove(P_A); remove(T_A);
    remove(P_L2); remove(T_L2);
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
    a.parte = 1;   /* quem monta o struct a mao diz que parte esta a selar */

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
        TEST_ASSERT_EQUAL_INT(0, arquivo_abrir(&a, DATA, FORMATO_ORIGEM_NORMAL));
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

/*
 * O CORACAO das partes encadeadas, ponta a ponta e com arquivos de verdade:
 * grava tres linhas na parte 1, sela, reabre o mesmo dia, e a parte 2 tem de
 * nascer com `seq` = total da parte 1 + 1 e com a cadeia semeada no
 * `hash_final` da parte 1.
 *
 * Sao os dois valores que fazem do dia partido uma cadeia so. Sem eles o
 * arquivo abre na mesma e parece saudavel — e o Hub recebe duas provas que nao
 * se ligam uma a outra, com uma parte a poder sumir sem que nada acuse.
 */
void test_parte2_continua_o_seq_e_a_cadeia_da_parte1(void) {
    remove(P_L2); remove(T_L2);

    arquivo_t a = novo(0);
    TEST_ASSERT_EQUAL_INT(0, arquivo_abrir(&a, DATA, FORMATO_ORIGEM_NORMAL));
    TEST_ASSERT_EQUAL_UINT(1, a.parte);
    char hash[FORMATO_HASH_HEX] = {0};
    for (unsigned i = 1; i <= 3; i++) {
        char linha[FORMATO_LINHA_MAX];
        TEST_ASSERT_GREATER_THAN_INT(0, formato_linha_leitura(
            linha, sizeof linha, a.hash, a.seq, "2026-07-27T08:00:00-03:00",
            "SNR-01", "AREA-01", "temperatura", 19.8, "C", "4-20ma", "ok", 3,
            0.965, -0.12, hash));
        TEST_ASSERT_EQUAL_INT(0, arquivo_registrar_linha(&a, linha, hash));
    }
    TEST_ASSERT_EQUAL_INT(0, arquivo_selar(&a));

    /* O `.txt` da parte 1 esta la e nao se toca; o dia continua na parte 2. */
    arquivo_t b = novo(0);
    TEST_ASSERT_EQUAL_INT(0, arquivo_abrir(&b, DATA, FORMATO_ORIGEM_POS_SELAGEM));
    TEST_ASSERT_EQUAL_UINT(2, b.parte);
    TEST_ASSERT_EQUAL_UINT(4, b.seq);              /* 3 linhas + 1 */
    TEST_ASSERT_EQUAL_STRING(hash, b.hash);        /* o hash_final da parte 1 */

    /* E o cabecalho declara-o, assinado, para o Hub poder ver o mesmo. */
    char cab[4096];
    TEST_ASSERT_GREATER_THAN_INT(0, ler(P_L2, cab, sizeof cab));
    TEST_ASSERT_NOT_NULL(strstr(cab, "# schema_version: 4\n"));
    TEST_ASSERT_NOT_NULL(strstr(cab, "# parte: 2\n"));
    TEST_ASSERT_NOT_NULL(strstr(cab, "# seq_inicial: 4\n"));
    TEST_ASSERT_NOT_NULL(strstr(cab, "# origem: reabertura_pos_selagem\n"));
    char esperado[128];
    snprintf(esperado, sizeof esperado, "# continua_de_hash: %s\n", hash);
    TEST_ASSERT_NOT_NULL(strstr(cab, esperado));

    /*
     * E o `# hdr_sig:` assina o hash DESTE cabecalho, nao o da parte anterior.
     * Sao dois valores diferentes numa parte 2+ — a cadeia semeia num, a
     * assinatura do cabecalho cobre o outro — e troca-los deixava o cabecalho
     * desta parte sem assinatura nenhuma, com o servidor a recusar o arquivo
     * inteiro e nada a acusar deste lado.
     */
    char *fim_cab = strstr(cab, "# hdr_sig: ");
    TEST_ASSERT_NOT_NULL(fim_cab);
    char canonico[4096];
    size_t n_can = (size_t)(fim_cab - cab);
    memcpy(canonico, cab, n_can);
    canonico[n_can] = '\0';
    char h_cab[FORMATO_HASH_HEX], sig_cab[ASSINADOR_SIG_B64_MAX], linha_sig[256];
    formato_hash_seed(canonico, h_cab);
    TEST_ASSERT_EQUAL_INT(0, assinador_assinar_hash(h_cab, sig_cab, sizeof sig_cab));
    snprintf(linha_sig, sizeof linha_sig, "# hdr_sig: %s\n", sig_cab);
    TEST_ASSERT_NOT_NULL(strstr(cab, linha_sig));

    TEST_ASSERT_EQUAL_INT(0, arquivo_fechar(&b));

    remove(P_L2); remove(T_L2);
}

/*
 * O `arquivo_dia_tem_selado` e o `arquivo_abrir` DE VERDADE, um contra o outro,
 * com arquivos de verdade.
 *
 * Sao as duas metades da decisao da coleta e viviam sem prova conjunta: no
 * test_coleta_arquivo os dois sao de mentira e concordam por construcao, e aqui
 * o tem_selado nunca era chamado. Se um dia divergirem — o tem_selado a dizer
 * "nao ha nada" e o abrir a escolher a parte 2 — a coleta poe `origem: normal`
 * num cabecalho v4, que e rotulo errado em prova assinada.
 */
void test_tem_selado_e_abrir_concordam_sobre_o_mesmo_dia(void) {
    remove(P_L2); remove(T_L2);

    arquivo_t a = novo(0);
    TEST_ASSERT_EQUAL_INT(0, arquivo_dia_tem_selado(&a, DATA));   /* dia limpo */
    TEST_ASSERT_EQUAL_INT(0, arquivo_abrir(&a, DATA, FORMATO_ORIGEM_NORMAL));
    TEST_ASSERT_EQUAL_UINT(1, a.parte);

    /* Um `.parcial` aberto nao e um dia selado. */
    TEST_ASSERT_EQUAL_INT(0, arquivo_dia_tem_selado(&a, DATA));
    TEST_ASSERT_EQUAL_INT(0, arquivo_selar(&a));

    /* Agora sim — e o abrir tem de concordar, escolhendo a parte 2. */
    arquivo_t b = novo(0);
    TEST_ASSERT_EQUAL_INT(1, arquivo_dia_tem_selado(&b, DATA));
    TEST_ASSERT_EQUAL_INT(0, arquivo_abrir(&b, DATA, FORMATO_ORIGEM_POS_SELAGEM));
    TEST_ASSERT_EQUAL_UINT(2, b.parte);
    TEST_ASSERT_EQUAL_INT(0, arquivo_fechar(&b));

    remove(P_L2); remove(T_L2);
}

/*
 * A releitura de uma parte 2 tem de dar os MESMOS valores com que ela foi
 * aberta. A cadeia dela semeia no hash_final da parte 1, nao no hash do proprio
 * cabecalho — e a reparacao de cauda passa por aqui tanto na retomada como na
 * SELAGEM. Com a semente errada nada bate na primeira linha, a parte inteira e
 * truncada, e o rodape sai com zero linhas: o codigo que existe para salvar a
 * prova era o que a apagava.
 */
void test_parte2_e_retomada_e_selada_sem_perder_linhas(void) {
    remove(P_L2); remove(T_L2);

    arquivo_t a = novo(0);
    TEST_ASSERT_EQUAL_INT(0, arquivo_abrir(&a, DATA, FORMATO_ORIGEM_NORMAL));
    char hash1[FORMATO_HASH_HEX] = {0};
    for (unsigned i = 1; i <= 3; i++) {
        char linha[FORMATO_LINHA_MAX];
        formato_linha_leitura(linha, sizeof linha, a.hash, a.seq,
                              "2026-07-27T08:00:00-03:00", "SNR-01", "AREA-01",
                              "temperatura", 19.8, "C", "4-20ma", "ok", 3,
                              0.965, -0.12, hash1);
        TEST_ASSERT_EQUAL_INT(0, arquivo_registrar_linha(&a, linha, hash1));
    }
    TEST_ASSERT_EQUAL_INT(0, arquivo_selar(&a));

    /* Parte 2 com duas linhas, e depois um reboot no meio dela. */
    arquivo_t b = novo(0);
    TEST_ASSERT_EQUAL_INT(0, arquivo_abrir(&b, DATA, FORMATO_ORIGEM_POS_SELAGEM));
    char hash2[FORMATO_HASH_HEX] = {0};
    for (unsigned i = 1; i <= 2; i++) {
        char linha[FORMATO_LINHA_MAX];
        formato_linha_leitura(linha, sizeof linha, b.hash, b.seq,
                              "2026-07-27T09:00:00-03:00", "SNR-01", "AREA-01",
                              "temperatura", 20.1, "C", "4-20ma", "ok", 3,
                              0.965, -0.12, hash2);
        TEST_ASSERT_EQUAL_INT(0, arquivo_registrar_linha(&b, linha, hash2));
    }
    TEST_ASSERT_EQUAL_INT(0, arquivo_fechar(&b));

    arquivo_t c = novo(0);
    TEST_ASSERT_EQUAL_INT(0, arquivo_abrir(&c, DATA, FORMATO_ORIGEM_NORMAL));
    TEST_ASSERT_EQUAL_UINT(2, c.parte);            /* retomou, nao abriu a 3 */
    TEST_ASSERT_EQUAL_UINT(6, c.seq);              /* 3 da parte 1 + 2 + 1 */
    TEST_ASSERT_EQUAL_STRING(hash2, c.hash);       /* e a cadeia nao recomecou */
    TEST_ASSERT_EQUAL_INT(0, arquivo_selar(&c));

    /* O rodape da parte 2 leva o total do DIA — e ele que vira o seq_inicial da
     * parte 3 — e o hash_final tem de ser o elo da ultima linha, nao o de uma
     * cadeia recalculada do zero. */
    char selado[8192];
    TEST_ASSERT_GREATER_THAN_INT(0, ler(T_L2, selado, sizeof selado));
    TEST_ASSERT_NOT_NULL(strstr(selado, "\n# total_linhas: 5\n"));
    char esperado[128];
    snprintf(esperado, sizeof esperado, "\n# hash_final: %s\n", hash2);
    TEST_ASSERT_NOT_NULL(strstr(selado, esperado));

    remove(P_L2); remove(T_L2);
}

/* Sem o rodape da anterior nao se sabe onde a cadeia continua. Inventar um elo
 * era escrever prova falsa, entao recusa-se a abrir. */
void test_parte2_sem_rodape_legivel_na_anterior_e_recusada(void) {
    escrever(T_L, "ja selado, mas sem rodape nenhum\n");
    arquivo_t a = novo(0);
    TEST_ASSERT_EQUAL_INT(-1, arquivo_abrir(&a, DATA, FORMATO_ORIGEM_NORMAL));
}

/*
 * O cabecalho de parte 2 DANIFICADO: um byte nao-hex no `continua_de_hash`.
 *
 * "Nao ha bloco de parte" e "o bloco esta estragado" chegam os dois como -1 do
 * formato_parse_cabecalho_parte, e tratar os dois igual mandava este arquivo
 * semear no hash do proprio cabecalho — que nao bate na primeira linha, corta o
 * corpo todo e devolve 0 como se nada fosse. Medido antes da correccao: duas
 * linhas assinadas evaporadas (959 -> 611 bytes), `seq` de volta a 1 (a colidir
 * com a numeracao da parte 1) e NADA guardado de parte. E o defeito que o
 * semear() nasceu para corrigir, um passo ao lado — e o arquivo_selar passa
 * pelo mesmo caminho, portanto a parte sairia selada com `total_linhas: 0` e um
 * hash_final que nada produz.
 *
 * O que tem de acontecer e o mesmo do cabecalho ilegivel da parte 1: o que nao
 * se consegue provar vai de parte, NAO por baixo de um arquivo novo. E a coleta
 * segue — a parte nasce outra vez, com a cadeia lida do rodape da parte 1.
 * Guardar a prova e continuar a gravar nao sao alternativas.
 */
void test_parte2_com_cabecalho_danificado_e_guardada_nao_apagada(void) {
    remove(P_L2); remove(T_L2); remove(P_L2 ".corrompido");

    /* Parte 1 selada, e uma parte 2 de verdade com duas linhas assinadas. */
    arquivo_t a = novo(0);
    TEST_ASSERT_EQUAL_INT(0, arquivo_abrir(&a, DATA, FORMATO_ORIGEM_NORMAL));
    char linha[FORMATO_LINHA_MAX], hash[FORMATO_HASH_HEX];
    formato_linha_leitura(linha, sizeof linha, a.hash, a.seq,
                          "2026-07-27T08:00:00-03:00", "SNR-01", "AREA-01",
                          "temperatura", 19.8, "C", "4-20ma", "ok", 3,
                          0.965, -0.12, hash);
    TEST_ASSERT_EQUAL_INT(0, arquivo_registrar_linha(&a, linha, hash));
    TEST_ASSERT_EQUAL_INT(0, arquivo_selar(&a));

    arquivo_t b = novo(0);
    TEST_ASSERT_EQUAL_INT(0, arquivo_abrir(&b, DATA, FORMATO_ORIGEM_POS_SELAGEM));
    TEST_ASSERT_EQUAL_UINT(2, b.parte);
    for (unsigned i = 0; i < 2; i++) {
        formato_linha_leitura(linha, sizeof linha, b.hash, b.seq,
                              "2026-07-27T09:00:00-03:00", "SNR-01", "AREA-01",
                              "temperatura", 20.1, "C", "4-20ma", "ok", 3,
                              0.965, -0.12, hash);
        TEST_ASSERT_EQUAL_INT(0, arquivo_registrar_linha(&b, linha, hash));
    }
    TEST_ASSERT_EQUAL_INT(0, arquivo_fechar(&b));

    /* Um byte do hash deixa de ser hex. O arquivo continua com tudo la. */
    char conteudo[8192];
    long tam = ler(P_L2, conteudo, sizeof conteudo);
    TEST_ASSERT_GREATER_THAN_INT(0, tam);
    char *p = strstr(conteudo, "# continua_de_hash: ");
    TEST_ASSERT_NOT_NULL(p);
    p[strlen("# continua_de_hash: ")] = 'z';        /* 'z' nao e hex */
    escrever(P_L2, conteudo);

    arquivo_t c = novo(0);
    TEST_ASSERT_EQUAL_INT(0, arquivo_abrir(&c, DATA, FORMATO_ORIGEM_NORMAL));

    /* As duas linhas assinadas continuam a existir, postas de parte como manda
     * a casa (test_cabecalho_ilegivel_e_posto_de_parte_nao_apagado) — e com o
     * arquivo INTEIRO, byte a byte, nao um resto truncado. */
    char guardado[8192];
    TEST_ASSERT_EQUAL_INT(tam, ler(P_L2 ".corrompido", guardado, sizeof guardado));
    TEST_ASSERT_NOT_NULL(strstr(guardado, "|SNR-01|"));

    /* E a parte 2 renasceu com a cadeia da parte 1, em vez de recomecar em 1 —
     * que era o outro meio do defeito: `seq` repetido dentro do mesmo dia. */
    TEST_ASSERT_EQUAL_UINT(2, c.parte);
    TEST_ASSERT_EQUAL_UINT(2, c.seq);            /* 1 linha na parte 1, + 1 */
    TEST_ASSERT_EQUAL_INT(0, arquivo_fechar(&c));

    remove(P_L2); remove(T_L2); remove(P_L2 ".corrompido");
}

/*
 * O MESMO cabecalho danificado, mas numa parte 2 com ZERO linhas de corpo — a
 * que a energia apanhou logo depois de criar o arquivo.
 *
 * Passa pelo outro ponto de semeadura do arquivo_reparar_cauda (o de depois do
 * laco, quando nunca se chegou a uma linha), e sem este teste esse ramo ficava
 * sem prova: nada e truncado, porque nao ha corpo, mas o `hash` e o `seq` saem
 * do cabecalho errado. A primeira linha gravada a seguir encadeava fora da
 * cadeia do dia e reusava um `seq` da parte 1 — calado, e assinado.
 */
void test_parte2_vazia_com_cabecalho_danificado_tambem_e_guardada(void) {
    remove(P_L2); remove(T_L2); remove(P_L2 ".corrompido");

    arquivo_t a = novo(0);
    TEST_ASSERT_EQUAL_INT(0, arquivo_abrir(&a, DATA, FORMATO_ORIGEM_NORMAL));
    char linha[FORMATO_LINHA_MAX], hash[FORMATO_HASH_HEX];
    formato_linha_leitura(linha, sizeof linha, a.hash, a.seq,
                          "2026-07-27T08:00:00-03:00", "SNR-01", "AREA-01",
                          "temperatura", 19.8, "C", "4-20ma", "ok", 3,
                          0.965, -0.12, hash);
    TEST_ASSERT_EQUAL_INT(0, arquivo_registrar_linha(&a, linha, hash));
    TEST_ASSERT_EQUAL_INT(0, arquivo_selar(&a));

    /* Parte 2 criada e abandonada antes da primeira linha. */
    arquivo_t b = novo(0);
    TEST_ASSERT_EQUAL_INT(0, arquivo_abrir(&b, DATA, FORMATO_ORIGEM_POS_SELAGEM));
    TEST_ASSERT_EQUAL_INT(0, arquivo_fechar(&b));

    char conteudo[8192];
    long tam = ler(P_L2, conteudo, sizeof conteudo);
    TEST_ASSERT_GREATER_THAN_INT(0, tam);
    char *p = strstr(conteudo, "# continua_de_hash: ");
    TEST_ASSERT_NOT_NULL(p);
    p[strlen("# continua_de_hash: ")] = 'z';
    escrever(P_L2, conteudo);

    arquivo_t c = novo(0);
    TEST_ASSERT_EQUAL_INT(0, arquivo_abrir(&c, DATA, FORMATO_ORIGEM_NORMAL));
    char guardado[8192];
    TEST_ASSERT_EQUAL_INT(tam, ler(P_L2 ".corrompido", guardado, sizeof guardado));
    TEST_ASSERT_EQUAL_UINT(2, c.seq);            /* continua a parte 1, nao 1 */
    TEST_ASSERT_EQUAL_STRING(hash, c.hash);
    TEST_ASSERT_EQUAL_INT(0, arquivo_fechar(&c));

    remove(P_L2); remove(T_L2); remove(P_L2 ".corrompido");
}

/*
 * O caminho "posto de parte -> recriar" numa parte 2+.
 *
 * O `.parcial` da parte 2 existe mas nao tem cabecalho, entao e guardado e a
 * parte nasce de novo — e e AI que ela precisa do rodape da parte 1. Enquanto o
 * "vai criar?" foi adivinhado por `!ha_parcial`, este caso caia no criar() com
 * a semente vazia, falhava, e o dia inteiro parava nesse ciclo (o abrir_dia
 * larga leituras E alarmes) com um log a queixar-se do cabecalho — que nao era
 * o que faltava.
 */
void test_parte2_posta_de_parte_renasce_com_a_cadeia_da_parte1(void) {
    remove(P_L2); remove(T_L2); remove(P_L2 ".corrompido");

    arquivo_t a = novo(0);
    TEST_ASSERT_EQUAL_INT(0, arquivo_abrir(&a, DATA, FORMATO_ORIGEM_NORMAL));
    char linha[FORMATO_LINHA_MAX], hash[FORMATO_HASH_HEX];
    for (unsigned i = 0; i < 3; i++) {
        formato_linha_leitura(linha, sizeof linha, a.hash, a.seq,
                              "2026-07-27T08:00:00-03:00", "SNR-01", "AREA-01",
                              "temperatura", 19.8, "C", "4-20ma", "ok", 3,
                              0.965, -0.12, hash);
        TEST_ASSERT_EQUAL_INT(0, arquivo_registrar_linha(&a, linha, hash));
    }
    TEST_ASSERT_EQUAL_INT(0, arquivo_selar(&a));

    /* A `.p2.parcial` que a energia apanhou a meio da criacao: sem hdr_sig. */
    escrever(P_L2, "# schema_version: 4\n# tipo_arquivo: le");

    arquivo_t b = novo(0);
    TEST_ASSERT_EQUAL_INT(0, arquivo_abrir(&b, DATA, FORMATO_ORIGEM_POS_SELAGEM));
    TEST_ASSERT_EQUAL_UINT(2, b.parte);
    TEST_ASSERT_EQUAL_UINT(4, b.seq);            /* continua as 3 da parte 1 */
    TEST_ASSERT_EQUAL_STRING(hash, b.hash);      /* e no hash_final dela */
    TEST_ASSERT_EQUAL_INT(0, arquivo_fechar(&b));

    /* O que estava la ficou de parte, nao por baixo do arquivo novo. */
    char guardado[4096];
    TEST_ASSERT_GREATER_THAN_INT(0, ler(P_L2 ".corrompido", guardado, sizeof guardado));

    remove(P_L2); remove(T_L2); remove(P_L2 ".corrompido");
}

/* -------------------------------------- recusas do arquivo_abrir --------- */

/*
 * `origem` nula e recusada MESMO no caminho de retomada, que e o unico em que
 * ela nunca chegaria ao formato_montar_cabecalho. Sem este guard uma retomada
 * com origem nula passava calada e so quebrava na proxima parte que nascesse.
 */
void test_abrir_recusa_origem_nula_ao_retomar(void) {
    char seed[FORMATO_HASH_HEX], fim[FORMATO_HASH_HEX];
    montar_parcial(P_L, 0, 1, seed, fim);
    arquivo_t a = novo(0);
    TEST_ASSERT_EQUAL_INT(-1, arquivo_abrir(&a, DATA, NULL));
    TEST_ASSERT_NULL(a.f);
}

/*
 * O `.parcial` que a reparacao nao consegue sequer LER — cabecalho maior que o
 * CABECALHO_MAX, sem hdr_sig a vista. Isso e -1 e nao ARQUIVO_ERRO_SEM_CABECALHO,
 * e a diferenca custa um dia: tratar o -1 como "sem cabecalho" mandava o
 * arquivo_abrir criar um `.parcial` novo POR CIMA de linhas assinadas.
 */
void test_parcial_ilegivel_nao_e_recriado_por_cima(void) {
    char enorme[4096];
    size_t n = 0;
    while (n < 2000) {
        n += (size_t)snprintf(enorme + n, sizeof enorme - n,
                              "# preenchimento_%04u: xxxxxxxxxxxxxxxxxxxxxxxxxxxx\n",
                              (unsigned)n);
    }
    escrever(P_L, enorme);
    char antes[8192];
    long tam = ler(P_L, antes, sizeof antes);

    arquivo_t a = novo(0);
    TEST_ASSERT_EQUAL_INT(-1, arquivo_abrir(&a, DATA, FORMATO_ORIGEM_NORMAL));

    char depois[8192];
    TEST_ASSERT_EQUAL_INT(tam, ler(P_L, depois, sizeof depois));
    TEST_ASSERT_EQUAL_STRING(antes, depois);
}

/*
 * O `.parcial` sem cabecalho que nao se consegue por de parte. Se o
 * `<nome>.corrompido` estiver ocupado por um diretorio com coisas dentro, o
 * remove nao o tira e o rename falha — e ai NAO se segue para o criar(), que
 * escreveria "wb" por cima do arquivo que nao se conseguiu salvar.
 */
void test_parcial_sem_cabecalho_que_nao_se_consegue_guardar_nao_e_recriado(void) {
    escrever(P_L, "# schema_version: 3\n# tipo_arquivo: le");
    char antes[4096];
    long tam = ler(P_L, antes, sizeof antes);

    /* Diretorio NAO VAZIO no lugar do destino: em POSIX o remove() faz rmdir e
     * levava um diretorio vazio; com um arquivo dentro falha nos dois sistemas. */
    criar_dir(P_L ".corrompido");
    escrever(P_L ".corrompido/ocupado", "x\n");

    arquivo_t a = novo(0);
    TEST_ASSERT_EQUAL_INT(-1, arquivo_abrir(&a, DATA, FORMATO_ORIGEM_NORMAL));

    char depois[4096];
    TEST_ASSERT_EQUAL_INT(tam, ler(P_L, depois, sizeof depois));
    TEST_ASSERT_EQUAL_STRING(antes, depois);

    remove(P_L ".corrompido/ocupado");
    remover_dir(P_L ".corrompido");
}

/* O criar() a falhar tem de sair como -1 e sem descritor: um 0 aqui deixava a
 * coleta a escrever por um `a->f` nulo a cada leitura. */
void test_abrir_com_criar_a_falhar_devolve_erro(void) {
    arquivo_t a = novo(0);
    g_falha_fingerprint = 1;
    TEST_ASSERT_EQUAL_INT(-1, arquivo_abrir(&a, DATA, FORMATO_ORIGEM_NORMAL));
    TEST_ASSERT_NULL(a.f);
}

void test_segmento_de_caminho_invalido_e_recusado(void) {
    static const char *MAUS[] = { "", ".", "..", "a/b", "a\\b", "a:b" };
    for (unsigned i = 0; i < sizeof MAUS / sizeof MAUS[0]; i++) {
        arquivo_t a = novo(0);
        snprintf(a.hub_id, sizeof a.hub_id, "%s", MAUS[i]);
        TEST_ASSERT_EQUAL_INT(-1, arquivo_abrir(&a, DATA, FORMATO_ORIGEM_NORMAL));
    }
    /* E a data tem de ter exactamente 10 caracteres. */
    arquivo_t a = novo(0);
    TEST_ASSERT_EQUAL_INT(-1, arquivo_abrir(&a, "2026-7-27", FORMATO_ORIGEM_NORMAL));
    TEST_ASSERT_EQUAL_INT(-1, arquivo_abrir(&a, "../../etc", FORMATO_ORIGEM_NORMAL));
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
    TEST_ASSERT_EQUAL_INT(0, arquivo_abrir(&a, DATA, FORMATO_ORIGEM_NORMAL));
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
    TEST_ASSERT_EQUAL_INT(0, arquivo_abrir(&b, DATA, FORMATO_ORIGEM_NORMAL));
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
    TEST_ASSERT_EQUAL_INT(0, arquivo_abrir(&a, DATA, FORMATO_ORIGEM_NORMAL));   /* o dia arranca de novo */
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
/* A parte 2 de ontem: existe porque a varredura passou a varrer partes. */
#define O_L2   DIR_T "/" ONTEM "_HUB-TEST-01-COL-TEST-01_leituras.p2.parcial"
#define O_L2T  DIR_T "/" ONTEM "_HUB-TEST-01-COL-TEST-01_leituras.p2.txt"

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
 * (isso apagava a coleta do proprio dia — o dia selado empurrava a coleta para
 * uma parte nova a cada volta), e nao tocar no arquivo de outro coletor que
 * esteja no mesmo cartao.
 */
void test_varredura_sela_orfaos_e_poupa_hoje_e_os_alheios(void) {
    /* As partes 2 tambem: a varredura passou a varre-las, portanto uma que
     * sobrasse de outro teste entrava na contagem deste. */
    remove(O_L); remove(O_LT); remove(O_A); remove(O_AT); remove(O_X);
    remove(O_L2); remove(O_L2T);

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

/*
 * O dia orfao que ja tinha sido partido: a parte 1 selada e a `.p2.parcial`
 * apanhada pela queda de energia. A varredura que so olhasse para a parte 1
 * dizia "nao ha nada aqui" e a p2 ficava presa no cartao para sempre — o mesmo
 * buraco que esta varredura existe para tapar, so que uma parte adiante.
 */
void test_varredura_sela_tambem_as_partes_2_de_um_dia_orfao(void) {
    remove(O_L); remove(O_LT); remove(O_A); remove(O_AT);
    remove(O_L2); remove(O_L2T);

    /* Parte 1 de ontem, com uma linha, selada. */
    arquivo_t a = novo(0);
    TEST_ASSERT_EQUAL_INT(0, arquivo_abrir(&a, ONTEM, FORMATO_ORIGEM_NORMAL));
    char linha[FORMATO_LINHA_MAX], hash[FORMATO_HASH_HEX];
    formato_linha_leitura(linha, sizeof linha, a.hash, a.seq,
                          "2026-07-26T08:00:00-03:00", "SNR-01", "AREA-01",
                          "temperatura", 19.8, "C", "4-20ma", "ok", 3,
                          0.965, -0.12, hash);
    TEST_ASSERT_EQUAL_INT(0, arquivo_registrar_linha(&a, linha, hash));
    TEST_ASSERT_EQUAL_INT(0, arquivo_selar(&a));

    /* Parte 2 aberta e abandonada: e o que a energia a ir-se deixa. */
    arquivo_t b = novo(0);
    TEST_ASSERT_EQUAL_INT(0, arquivo_abrir(&b, ONTEM, FORMATO_ORIGEM_POS_SELAGEM));
    TEST_ASSERT_EQUAL_UINT(2, b.parte);
    TEST_ASSERT_EQUAL_INT(0, arquivo_fechar(&b));

    /* Um alarmes de ontem tambem, para o contador nao ficar ambiguo. */
    char seed[FORMATO_HASH_HEX], fim[FORMATO_HASH_HEX];
    montar_parcial_em(O_A, 1, ONTEM, 0, seed, fim);

    arquivo_t modelo = novo(0);
    TEST_ASSERT_EQUAL_INT(2, arquivo_selar_orfaos(&modelo, DATA));
    TEST_ASSERT_EQUAL_INT(0, existe_ficheiro(O_L2));   /* deixou de ser parcial */
    TEST_ASSERT_EQUAL_INT(1, existe_ficheiro(O_L2T));

    /* E selada com a cadeia do dia inteiro: o total continua da parte 1. */
    char buf[8192];
    TEST_ASSERT_GREATER_THAN_INT(0, ler(O_L2T, buf, sizeof buf));
    TEST_ASSERT_NOT_NULL(strstr(buf, "\n# total_linhas: 1\n"));

    remove(O_LT); remove(O_L2T); remove(O_AT);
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
    RUN_TEST(test_parte2_continua_o_seq_e_a_cadeia_da_parte1);
    RUN_TEST(test_tem_selado_e_abrir_concordam_sobre_o_mesmo_dia);
    RUN_TEST(test_parte2_e_retomada_e_selada_sem_perder_linhas);
    RUN_TEST(test_parte2_sem_rodape_legivel_na_anterior_e_recusada);
    RUN_TEST(test_parte2_com_cabecalho_danificado_e_guardada_nao_apagada);
    RUN_TEST(test_parte2_vazia_com_cabecalho_danificado_tambem_e_guardada);
    RUN_TEST(test_parte2_posta_de_parte_renasce_com_a_cadeia_da_parte1);
    RUN_TEST(test_abrir_recusa_origem_nula_ao_retomar);
    RUN_TEST(test_parcial_ilegivel_nao_e_recriado_por_cima);
    RUN_TEST(test_parcial_sem_cabecalho_que_nao_se_consegue_guardar_nao_e_recriado);
    RUN_TEST(test_abrir_com_criar_a_falhar_devolve_erro);
    RUN_TEST(test_segmento_de_caminho_invalido_e_recusado);
    RUN_TEST(test_crlf_no_corpo_e_cauda_invalida);
    RUN_TEST(test_comentario_depois_do_corpo_e_cauda);
    RUN_TEST(test_conta_todas_as_linhas_descartadas);
    RUN_TEST(test_ultima_linha_sem_newline_e_descartada);
    RUN_TEST(test_cr_no_cabecalho_nao_apaga_o_dia);
    RUN_TEST(test_cabecalho_ilegivel_e_posto_de_parte_nao_apagado);
    RUN_TEST(test_varredura_sela_orfaos_e_poupa_hoje_e_os_alheios);
    RUN_TEST(test_varredura_sela_tambem_as_partes_2_de_um_dia_orfao);
    return UNITY_END();
}
