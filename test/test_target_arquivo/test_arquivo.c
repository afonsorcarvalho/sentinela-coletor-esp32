/*
 * Arquivo diario assinado no cartao. Corre NO ALVO (env:coletor): depende do
 * FatFs, do NVS e do mbedTLS, nenhum dos quais existe no env:native.
 *
 * OS CINCO PRIMEIROS SAO UMA SEQUENCIA SOBRE O MESMO FICHEIRO. O remove() do
 * primeiro e o unico reset, e cada um depende do estado que o anterior deixou:
 * corre-los isolados ou fora de ordem falha DE PROPOSITO. Nao "corrigir" isso
 * tornando-os independentes — o que se esta a provar e precisamente a
 * continuidade da cadeia entre aberturas, e um teste que abre um ficheiro novo
 * de cada vez nunca ve a retomada.
 *
 * Os dois ultimos sao independentes e usam ficheiros a parte (data 2026-07-28):
 * despejam na serial arquivos SELADOS de verdade, para os passar pelo
 * ingestao/validador.py real. Ver docs/BUILD.md.
 *
 * NUNCA formatar o cartao nem apagar nada que nao tenha "TEST" no nome: e um
 * cartao de prova, e o formato nao se desfaz.
 */
#include <stdio.h>
#include <string.h>
#include <unity.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "armazenamento/arquivo.h"
#include "armazenamento/sd.h"
#include "contrato/formato.h"
#include "crypto/assinador.h"
#include "ui/ui.h"

#define PARCIAL "/sdcard/2026-07-27_HUB-TEST-01-COL-TEST-01_leituras.parcial"
#define SELADO  "/sdcard/2026-07-27_HUB-TEST-01-COL-TEST-01_leituras.txt"

/* Ficheiro a parte, so para a verificacao cruzada com o ingestao/validador.py.
 * Data diferente de proposito: nao toca na sequencia dos cinco. */
#define DATA_X    "2026-07-28"
#define PARCIAL_X "/sdcard/2026-07-28_HUB-TEST-01-COL-TEST-01_leituras.parcial"
#define SELADO_X  "/sdcard/2026-07-28_HUB-TEST-01-COL-TEST-01_leituras.txt"
#define PARCIAL_A "/sdcard/2026-07-28_HUB-TEST-01-COL-TEST-01_alarmes.parcial"
#define SELADO_A  "/sdcard/2026-07-28_HUB-TEST-01-COL-TEST-01_alarmes.txt"

void setUp(void) {}
void tearDown(void) {}

/* Despeja um ficheiro selado na serial entre marcas, para o reconstruir na Pi e
 * o passar pelo ingestao/validador.py real. Ver docs/BUILD.md. */
static void despejar(const char *caminho, const char *marca) {
    FILE *f = fopen(caminho, "r");
    TEST_ASSERT_NOT_NULL(f);
    char buf[256];
    printf("\n===%s-INICIO===\n", marca);
    while (fgets(buf, sizeof buf, f)) fputs(buf, stdout);
    fclose(f);
    printf("===%s-FIM===\n", marca);
}

static arquivo_t novo_arquivo(void) {
    arquivo_t a;
    memset(&a, 0, sizeof a);
    strcpy(a.coletor_id, "COL-TEST-01");
    strcpy(a.hub_id, "HUB-TEST-01");
    strcpy(a.cliente_id, "CLI-000123");
    strcpy(a.site_id, "SITE-0001");
    strcpy(a.firmware, "0.1.0");
    strcpy(a.tz_offset, "-03:00");
    a.tipo = 0;
    return a;
}

void test_abrir_cria_parcial_com_cabecalho_e_hdr_sig(void) {
    remove(PARCIAL);
    remove(SELADO);   /* com o `.txt` la, o abrir passaria para a parte 2 */
    arquivo_t a = novo_arquivo();
    TEST_ASSERT_EQUAL_INT(0, arquivo_abrir(&a, "2026-07-27", FORMATO_ORIGEM_NORMAL));
    FILE *f = fopen(PARCIAL, "r");
    TEST_ASSERT_NOT_NULL(f);
    /* static: 2 KB na pilha desta tarefa falseavam a marca de agua que o
     * ===PILHA=== reporta, e o que se quer medir e a cadeia do arquivo, nao
     * o buffer do teste. Sequencia de um so fio, portanto nada partilha isto. */
    static char buf[2048];
    memset(buf, 0, sizeof buf);
    fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    TEST_ASSERT_NOT_NULL(strstr(buf, "# schema_version: 3\n"));
    TEST_ASSERT_NOT_NULL(strstr(buf, "\n# hdr_sig: "));
    TEST_ASSERT_EQUAL_UINT(1, a.seq);
    TEST_ASSERT_EQUAL_INT(0, arquivo_fechar(&a));
}

void test_registrar_linha_grava_com_assinatura(void) {
    arquivo_t a = novo_arquivo();
    arquivo_abrir(&a, "2026-07-27", FORMATO_ORIGEM_NORMAL);
    /* FORMATO_LINHA_MAX e nao 512: o maximo que uma chamada BEM SUCEDIDA de
     * formato_linha_leitura produz e 577 bytes, e um buffer de 512 devolvia -1
     * em entrada longa mas legal — sem sintoma nenhum aqui. */
    char linha[FORMATO_LINHA_MAX], hash[FORMATO_HASH_HEX];
    formato_linha_leitura(linha, sizeof linha, a.hash, a.seq,
        "2026-07-27T08:00:00-03:00", "SNR-EXP-TEMP-01", "AREA-EXPURGO",
        "temperatura", 19.8, "C", "4-20ma", "ok", 3, 0.9650, -0.1200, hash);
    TEST_ASSERT_EQUAL_INT(0, arquivo_registrar_linha(&a, linha, hash));
    TEST_ASSERT_EQUAL_UINT(2, a.seq);
    TEST_ASSERT_EQUAL_STRING(hash, a.hash);
    TEST_ASSERT_EQUAL_INT(0, arquivo_fechar(&a));
}

void test_reabrir_retoma_a_cadeia_sem_recomecar(void) {
    arquivo_t a = novo_arquivo();
    arquivo_abrir(&a, "2026-07-27", FORMATO_ORIGEM_NORMAL);
    char hash_antes[FORMATO_HASH_HEX];
    strcpy(hash_antes, a.hash);
    unsigned seq_antes = a.seq;
    /* Nao basta a e b concordarem: dois arranques que RECOMECAM a cadeia do zero
     * concordam tambem, e foi o que uma mutacao mostrou (trocar a retomada por
     * "criar sempre de novo" deixava este teste verde). O que prova a retomada e
     * o VALOR — a linha que o teste anterior gravou tem de estar contada. */
    TEST_ASSERT_EQUAL_UINT(2, seq_antes);

    arquivo_t b = novo_arquivo();
    arquivo_abrir(&b, "2026-07-27", FORMATO_ORIGEM_NORMAL);
    TEST_ASSERT_EQUAL_STRING(hash_antes, b.hash);
    TEST_ASSERT_EQUAL_UINT(seq_antes, b.seq);
    /* Fechar os dois: um descritor abandonado sobrevive a tarefa, e o
     * armazenamento_reavaliar() liberta o FIL por baixo dele se o cartao sair. */
    TEST_ASSERT_EQUAL_INT(0, arquivo_fechar(&a));
    TEST_ASSERT_EQUAL_INT(0, arquivo_fechar(&b));
}

void test_cauda_corrompida_e_descartada_na_retomada(void) {
    FILE *f = fopen(PARCIAL, "a");
    fputs("99|LIXO|SEM|HASH|VALIDO\n", f);
    fclose(f);

    char hash[FORMATO_HASH_HEX]; unsigned seq = 0, descartadas = 0;
    TEST_ASSERT_EQUAL_INT(0, arquivo_reparar_cauda(PARCIAL, hash, &seq, &descartadas));
    TEST_ASSERT_EQUAL_UINT(1, descartadas);

    f = fopen(PARCIAL, "r");
    static char buf[4096];   /* static: ver a nota do primeiro teste */
    memset(buf, 0, sizeof buf);
    fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    TEST_ASSERT_NULL(strstr(buf, "LIXO"));

    /* Um reparo que trunca cauda BOA e pior do que nao reparar: o teste acima
     * so prova metade. A linha valida que a sequencia gravou tem de continuar
     * la, e a cadeia tem de continuar a apontar para ela. */
    TEST_ASSERT_NOT_NULL(strstr(buf, "|SNR-EXP-TEMP-01|"));
    TEST_ASSERT_EQUAL_UINT(2, seq);
}

void test_selar_grava_rodape_e_renomeia_para_txt(void) {
    arquivo_t a = novo_arquivo();
    arquivo_abrir(&a, "2026-07-27", FORMATO_ORIGEM_NORMAL);
    TEST_ASSERT_EQUAL_INT(0, arquivo_selar(&a));
    TEST_ASSERT_NULL(fopen(PARCIAL, "r"));
    FILE *f = fopen(SELADO, "r");
    TEST_ASSERT_NOT_NULL(f);
    static char buf[4096];   /* static: ver a nota do primeiro teste */
    memset(buf, 0, sizeof buf);
    fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    TEST_ASSERT_NOT_NULL(strstr(buf, "\n# total_linhas: "));
    TEST_ASSERT_NOT_NULL(strstr(buf, "\n# hash_final: "));
    TEST_ASSERT_NOT_NULL(strstr(buf, "\n# assinatura: "));
}

/*
 * Nao e um teste: e a unica forma de tirar da placa um ficheiro SELADO de
 * verdade para o passar pelo ingestao/validador.py real. Os de cima
 * passam todos num ficheiro que o servidor recusaria — foi o que a T7 mediu
 * com a assinatura sobre os bytes errados. Receita em docs/BUILD.md.
 *
 * Tres linhas e nao uma: um ficheiro de uma linha nao exercita o encadeamento
 * linha->linha a partir do a->hash em memoria, so o semente->linha.
 */
void test_despeja_arquivo_selado_para_o_validador(void) {
    remove(PARCIAL_X);
    remove(SELADO_X);
    arquivo_t a = novo_arquivo();
    TEST_ASSERT_EQUAL_INT(0, arquivo_abrir(&a, DATA_X, FORMATO_ORIGEM_NORMAL));

    static const struct { const char *ts; double v; } L[] = {
        {"2026-07-28T08:00:00-03:00", 19.8},
        {"2026-07-28T08:00:30-03:00", 20.1},
        {"2026-07-28T08:01:00-03:00", 19.95},
    };
    for (unsigned i = 0; i < sizeof L / sizeof L[0]; i++) {
        char linha[FORMATO_LINHA_MAX], hash[FORMATO_HASH_HEX];
        TEST_ASSERT_GREATER_THAN_INT(0, formato_linha_leitura(
            linha, sizeof linha, a.hash, a.seq, L[i].ts, "SNR-EXP-TEMP-01",
            "AREA-EXPURGO", "temperatura", L[i].v, "C", "4-20ma", "ok", 3,
            0.9650, -0.1200, hash));
        TEST_ASSERT_EQUAL_INT(0, arquivo_registrar_linha(&a, linha, hash));
    }
    TEST_ASSERT_EQUAL_INT(0, arquivo_selar(&a));

    /* O total tem de ser conferido pelo VALOR: com `0` literal no lugar de
     * `seq - 1` a suite inteira continuava verde. */
    static char conf[4096];
    memset(conf, 0, sizeof conf);
    FILE *c = fopen(SELADO_X, "r");
    TEST_ASSERT_NOT_NULL(c);
    fread(conf, 1, sizeof conf - 1, c);
    fclose(c);
    TEST_ASSERT_NOT_NULL(strstr(conf, "\n# total_linhas: 3\n"));

    char pem[ASSINADOR_PEM_MAX];
    TEST_ASSERT_EQUAL_INT(0, assinador_pubkey_pem(pem, sizeof pem));
    despejar(SELADO_X, "ARQUIVO");
    printf("===PEM-INICIO===\n%s===PEM-FIM===\n", pem);
}

/*
 * Arquivo de ALARMES com zero eventos, selado na mesma.
 *
 * O contrato manda gerar e selar o arquivo de alarmes todos os dias mesmo sem
 * evento nenhum — e a prova POSITIVA de que houve monitorizacao (ARQUITETURA
 * §5). Nenhum dos cinco testes de cima passa por este caminho, e ele difere do
 * de leituras em tres sitios: o nome do ficheiro, o `tipo_arquivo` e as colunas
 * do cabecalho (sem `dia_anterior_hash_final`), e o `total_eventos` do rodape.
 * Sao tres ternarios sobre `a.tipo`, e um deles trocado produziria um ano
 * inteiro de arquivos recusados sem sintoma nenhum aqui.
 *
 * Com zero linhas o hash_final e a PROPRIA SEMENTE — o caminho em que
 * arquivo_reparar_cauda termina sem nunca ver uma linha de corpo.
 */
void test_alarmes_sem_eventos_sela_na_mesma(void) {
    remove(PARCIAL_A);
    remove(SELADO_A);
    arquivo_t a = novo_arquivo();
    a.tipo = 1;
    TEST_ASSERT_EQUAL_INT(0, arquivo_abrir(&a, DATA_X, FORMATO_ORIGEM_NORMAL));
    TEST_ASSERT_EQUAL_UINT(1, a.seq);

    /*
     * SELAR DUAS VEZES SEGUIDAS, no hardware real e com o assinador real.
     *
     * E a sequencia que empilhava rodapes: o arquivo_selar so limpa data_atual
     * em sucesso, portanto quem repete depois de o rename falhar voltava a
     * gravar um rodape — e, com zero linhas de corpo, o rodape anterior tinha
     * sido dobrado para dentro do cabecalho canonico e envenenava a semente.
     * Aqui bloqueia-se o rename com um `.txt` ja existente para forcar a
     * primeira falha.
     */
    FILE *bloqueio = fopen(SELADO_A, "w");
    TEST_ASSERT_NOT_NULL(bloqueio);
    fputs("bloqueio\n", bloqueio);
    fclose(bloqueio);
    TEST_ASSERT_NOT_EQUAL_INT(0, arquivo_selar(&a));   /* rename falha */
    TEST_ASSERT_EQUAL_INT(0, remove(SELADO_A));
    TEST_ASSERT_EQUAL_INT(0, arquivo_selar(&a));       /* agora passa */

    FILE *f = fopen(SELADO_A, "r");
    TEST_ASSERT_NOT_NULL(f);
    static char buf[2048];
    memset(buf, 0, sizeof buf);
    fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    TEST_ASSERT_NOT_NULL(strstr(buf, "# tipo_arquivo: alarmes\n"));
    TEST_ASSERT_NOT_NULL(strstr(buf, "\n# total_eventos: 0\n"));
    TEST_ASSERT_NULL(strstr(buf, "dia_anterior_hash_final"));
    TEST_ASSERT_NULL(strstr(buf, "total_linhas"));

    /* UM rodape, nao dois: e o que a segunda selagem nao pode ter empilhado. */
    const char *p = strstr(buf, "# hash_final:");
    TEST_ASSERT_NOT_NULL(p);
    TEST_ASSERT_NULL(strstr(p + 1, "# hash_final:"));

    despejar(SELADO_A, "ALARMES");
}

/*
 * A suite corre numa tarefa PROPRIA, com o nome e a pilha da tarefa de coleta.
 *
 * Duas razoes, e as duas sao medicao e nao arrumacao: (1) a tarefa do app_main
 * tem CONFIG_ESP_MAIN_TASK_STACK_SIZE = 3584 bytes, e so o assinador ja pediu
 * ~3250 na T7 — a suite estouraria a pilha antes de falhar um assert; (2) a T8
 * sobe a pilha da coleta de 4096 para 8192 e essa subida tem de ser MEDIDA, nao
 * estimada. Aqui a marca de agua sai sobre exactamente a cadeia que a coleta vai
 * percorrer: formato_linha_* -> assinador_assinar_hash -> FatFs -> SPI.
 */
static void tarefa_testes(void *arg) {
    (void)arg;
    UNITY_BEGIN();
    RUN_TEST(test_abrir_cria_parcial_com_cabecalho_e_hdr_sig);
    RUN_TEST(test_registrar_linha_grava_com_assinatura);
    RUN_TEST(test_reabrir_retoma_a_cadeia_sem_recomecar);
    RUN_TEST(test_cauda_corrompida_e_descartada_na_retomada);
    RUN_TEST(test_selar_grava_rodape_e_renomeia_para_txt);
    RUN_TEST(test_despeja_arquivo_selado_para_o_validador);
    RUN_TEST(test_alarmes_sem_eventos_sela_na_mesma);
    printf("\n===PILHA=== coleta(8192): %u bytes livres no pico\n",
           (unsigned)uxTaskGetStackHighWaterMark(NULL));
    UNITY_END();
    vTaskDelete(NULL);
}

void app_main(void) {
    /* ui_iniciar() PRIMEIRO: e ele que cria o barramento I2C e o expansor CH422G
     * onde vive o CS do cartao (sd.h). Sem isto o esp_vfs_fat_sdspi_mount nao
     * consegue seleccionar o SD e a suite inteira falha a abrir ficheiros. */
    ui_iniciar();

    /* Esperar que o leitor de testes do PlatformIO abra a porta — armadilha 13,
     * a mesma do test_target_cripto. Com --no-reset a placa nao reinicia quando
     * a porta abre, portanto sem esta espera o Unity acabaria antes de alguem
     * estar a ouvir e a saida ia para o lixo. NAO trocar por
     * usb_serial_jtag_is_connected(): comeca em true e o pio test fica pendurado
     * (ja foi tentado na T7; ver o comentario la e docs/BUILD.md). */
    vTaskDelay(pdMS_TO_TICKS(12000));

    printf("\n[test_target_arquivo] a comecar\n");

    if (armazenamento_montar_sd() != 0) {
        printf("[test_target_arquivo] SEM CARTAO — a suite nao pode correr\n");
    }
    assinador_iniciar();

    xTaskCreate(tarefa_testes, "coleta", 8192, NULL, 3, NULL);
}
