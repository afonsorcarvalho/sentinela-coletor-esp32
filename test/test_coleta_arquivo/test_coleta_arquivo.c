/*
 * A maquina de estados do arquivo diario dentro da coleta, NO HOST.
 *
 * O `coleta.c` nao tinha teste nenhum, e foi exactamente ai que a revisao
 * encontrou os dois defeitos mais caros da ligacao — nenhum deles precisava de
 * placa, os dois viviam numa funcao pura de cinco entradas:
 *
 *   manter_arquivo(data, tem_data)
 *     + armazenamento_montado()
 *     + config_identidade_completa(instantaneo)
 *     + config_versao_aplicada()
 *
 * O que se prova aqui e a SEQUENCIA de chamadas ao modulo de arquivo — abrir,
 * selar, largar, varrer — e COM QUE IDENTIDADE se abre. Os bytes do ficheiro
 * sao problema do test_arquivo_cauda e do test_target_arquivo; aqui o arquivo_*
 * inteiro e de mentira, de proposito: um teste que escrevesse ficheiros de
 * verdade nao conseguiria dizer se o dia foi selado ou apenas fechado.
 *
 * ESP_PLATFORM definido a mao (ver a nota junto do #define): e o que faz o
 * config_agente.h declarar as duas funcoes da config vigente. A METADE ESP do
 * config_agente.c nao entra nesta unidade — ela e compilada a parte, pelo
 * build_src_filter, e sem ESP_PLATFORM.
 */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <unity.h>

/* O config_agente.h esconde config_copiar_vigente/config_versao_aplicada atras
 * de #ifdef ESP_PLATFORM (so o alvo as define). O coleta.c chama-as, portanto
 * sem isto nem compila. As definicoes sao as de mentira, la em baixo. */
#define ESP_PLATFORM 1

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_heap_caps.h"
#include "esp_task_wdt.h"
#include "esp_timer.h"

#include "app/coleta.h"
#include "armazenamento/arquivo.h"
#include "armazenamento/eventos.h"
#include "armazenamento/sd.h"
#include "contrato/formato.h"
#include "medicao/leitor.h"
#include "rede/config_agente.h"
#include "ui/ui.h"

/* --------------------------------------------------------------------------
 * O mundo de mentira. Tudo o que o coleta.c chama e que o host nao tem.
 * ----------------------------------------------------------------------- */

/* Um registo do que o modulo de arquivo recebeu. E isto que os testes leem: o
 * que interessa nao e o valor de retorno de nada, e a sequencia de operacoes. */
#define DIARIO_MAX 64
static char g_diario[DIARIO_MAX][96];
static int g_n_diario;

static void anotar(const char *fmt, ...) {
    if (g_n_diario >= DIARIO_MAX) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g_diario[g_n_diario], sizeof g_diario[0], fmt, ap);
    va_end(ap);
    g_n_diario++;
}

static int anotado(const char *texto) {
    for (int i = 0; i < g_n_diario; i++) {
        if (strcmp(g_diario[i], texto) == 0) return 1;
    }
    return 0;
}

static int quantos(const char *texto) {
    int n = 0;
    for (int i = 0; i < g_n_diario; i++) {
        if (strcmp(g_diario[i], texto) == 0) n++;
    }
    return n;
}

/* Estado que os testes manipulam. */
static int g_montado = 1;
static int g_ret_abrir;             /* o que o arquivo_abrir devolve */
static int g_ret_selar;             /* o que o arquivo_selar devolve */
static int g_ret_orfaos;            /* o que o arquivo_selar_orfaos devolve */
static int g_falhar_gravacao;
static config_t g_vigente;
static int64_t g_agora_us;
static char g_data[11];
static int g_tem_data = 1;
static void (*g_gancho_desmontar)(void);

/* --- armazenamento/sd --- */
int armazenamento_montado(void) { return g_montado; }
void armazenamento_ao_desmontar(void (*cb)(void)) { g_gancho_desmontar = cb; }
int armazenamento_reavaliar(void) { return 0; }
int armazenamento_espaco_kb(unsigned long *l, unsigned long *t) {
    if (l) *l = 1024;
    if (t) *t = 2048;
    return 0;
}
int armazenamento_anexar_linha(const char *c, const char *l) { (void)c; (void)l; return 0; }
int armazenamento_montar_sd(void) { return 0; }

/* --- armazenamento/arquivo --- */
/* A origem fica FORA do diario e num global proprio: o diario e comparado por
 * igualdade exacta em oito asserçoes, e acrescentar um campo a linha obrigava a
 * reescrever todas sem provar mais nada. */
static char g_ultima_origem[32];

/*
 * O ESTADO DO CARTAO que o de mentira finge: quantas partes deste dia ja estao
 * seladas, e quantas linhas o rodape da ultima delas declara.
 *
 * Nao e decoracao: e o que faz o `arquivo_abrir` daqui responder o mesmo que o
 * de verdade responde depois de um dia selado — parte seguinte, `seq` a
 * continuar do total. Os BYTES desse arquivo sao provados no test_arquivo_cauda
 * (test_parte2_continua_o_seq_e_a_cadeia_da_parte1, com arquivos de verdade);
 * o que se prova AQUI e a decisao da coleta.
 */
static unsigned g_partes_seladas;
static unsigned g_total_selado;

int arquivo_dia_tem_selado(const arquivo_t *a, const char *data) {
    anotar("tem_selado? %s hub=%s", data, a->hub_id);
    return g_partes_seladas > 0;
}

int arquivo_abrir(arquivo_t *a, const char *data, const char *origem) {
    anotar("abrir %s %s hub=%s", data, a->tipo ? "alarmes" : "leituras", a->hub_id);
    snprintf(g_ultima_origem, sizeof g_ultima_origem, "%s", origem ? origem : "(nulo)");
    if (g_ret_abrir != 0) return g_ret_abrir;
    /* Como o de verdade: deixa data_atual, parte e seq prontos, e o descritor
     * aberto. O `f` nao e NULL para que o arquivo_fechar de mentira o veja. */
    snprintf(a->data_atual, sizeof a->data_atual, "%s", data);
    a->seq = g_total_selado + 1;
    a->parte = g_partes_seladas + 1;
    a->f = (FILE *)1;
    return 0;
}

/* O coleta.c e o PRIMEIRO chamador do log tecnico. Entra no diario para se
 * poder afirmar que a transicao ficou registrada no cartao — foi a falta
 * exacta que deixou o incidente de 2026-08-01 sem rastro nenhum. */
void eventos_registrar(const char *fmt, ...) {
    char msg[128];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    anotar("evento: %s", msg);
}
int arquivo_selar(arquivo_t *a) {
    anotar("selar %s %s", a->data_atual, a->tipo ? "alarmes" : "leituras");
    a->f = NULL;
    if (g_ret_selar != 0) return g_ret_selar;
    a->data_atual[0] = '\0';       /* o de verdade limpa so em sucesso */
    return 0;
}
int arquivo_fechar(arquivo_t *a) {
    if (a->f) anotar("fechar %s", a->tipo ? "alarmes" : "leituras");
    a->f = NULL;
    return 0;
}
int arquivo_selar_orfaos(const arquivo_t *modelo, const char *hoje) {
    anotar("varrer %s hub=%s", hoje, modelo->hub_id);
    return g_ret_orfaos;
}
int arquivo_registrar_linha(arquivo_t *a, const char *linha, const char *h) {
    (void)linha; (void)h;
    if (g_falhar_gravacao) return -1;
    a->seq++;
    return 0;
}
int arquivo_reparar_cauda(const char *c, char h[FORMATO_HASH_HEX], unsigned *s, unsigned *d) {
    (void)c; (void)h; (void)s; (void)d; return 0;
}

/* --- config_agente, metade do alvo --- */
unsigned config_versao_aplicada(void) { return g_vigente.config_version; }
void config_copiar_vigente(config_t *destino) { *destino = g_vigente; }

/* --- relogio --- */
int relogio_valido(void) { return g_tem_data; }
int relogio_data(char *s, size_t n) {
    if (!g_tem_data) return -1;
    snprintf(s, n, "%s", g_data);
    return 0;
}
int relogio_iso8601(char *s, size_t n) {
    if (!g_tem_data) return -1;
    snprintf(s, n, "%sT08:00:00-03:00", g_data);
    return 0;
}
void relogio_hora_curta(char *s, size_t n) { snprintf(s, n, "08:00:00"); }
void relogio_dia_curto(char *s, size_t n) { snprintf(s, n, "30/07"); }
const char *relogio_fonte(void) { return "NTP"; }

/* --- leitor: silencio no barramento, como a bancada da COM9 --- */
int leitor_iniciar(int u, int tx, int rx, int de, int b, char p, int s) {
    (void)u; (void)tx; (void)rx; (void)de; (void)b; (void)p; (void)s; return 0;
}
/* O barramento mudo da COM9 e o default; os testes que precisam de um canal a
 * ALARMAR trocam os dois — sem uma leitura "ok" o detector nunca emite evento e
 * o `gravar_alarme` nunca corre. */
static const char *g_status_leitura = "sensor_offline";
static double g_valor_leitura;

int leitor_ler_dispositivo(uint8_t e, canal_cfg_t *c, size_t n, leitura_t *saida) {
    (void)e; (void)c;
    for (size_t i = 0; i < n; i++) {
        saida[i].valor = g_valor_leitura;
        saida[i].status = g_status_leitura;
    }
    return strcmp(g_status_leitura, "ok") == 0 ? 0 : -1;
}
int leitor_sondar(uint8_t e, uint8_t f, uint16_t r, uint16_t q, uint8_t *b, size_t m, int t) {
    (void)e; (void)f; (void)r; (void)q; (void)b; (void)m; (void)t; return 0;
}
void leitor_estatistica(uint8_t e, int *r, unsigned *er, unsigned *l) {
    (void)e; *r = 0; *er = 0; *l = 0;
}

/* --- mqtt / wifi --- */
int mqtt_ligado(void) { return 1; }
const char *mqtt_motivo_falha(void) { return ""; }
int mqtt_publicar_telemetria(const char *a, const char *b, const char *c, double d,
                             const char *e, const char *f, const char *g) {
    (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; (void)g;
    anotar("telemetria");
    return 0;
}
int mqtt_publicar_alarme(const char *a, const char *b, const char *c, const char *d,
                         const char *e, const char *f, double g, int h, double i,
                         int j, double k) {
    (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; (void)g; (void)h; (void)i;
    (void)j; (void)k;
    return 0;
}
int mqtt_publicar_status(unsigned v, unsigned long u, unsigned long s, int r,
                         unsigned long hi, unsigned long hd) {
    (void)u; (void)s; (void)r; (void)hi; (void)hd;
    anotar("status v%u", v);
    return 0;
}
int wifi_ligado(void) { return 1; }
const char *wifi_ssid(void) { return "bancada"; }
int wifi_rssi(void) { return -50; }

/* --- ui --- */
void ui_registrar_sensor(const char *id, const char *a, const char *u, int tm,
                         double lm, int tM, double lM) {
    (void)a; (void)u; (void)tm; (void)lm; (void)tM; (void)lM;
    anotar("ui+ %s", id);
}
void ui_limpar_sensores(void) { anotar("ui-limpar"); }
void ui_atualizar_leitura(const char *id, double v, const char *u, const char *st,
                          int al, int tm, double lm, int tM, double lM) {
    (void)v; (void)u; (void)al; (void)tm; (void)lm; (void)tM; (void)lM;
    anotar("ui= %s %s", id, st);
}
void ui_alarme_mostrar(const char *id, double v, const char *d, unsigned long s) {
    (void)v; (void)d; (void)s; anotar("alarme+ %s", id);
}
void ui_alarme_esconder(const char *id) { anotar("alarme- %s", id); }
void ui_atualizar_status(int w, int m, int s, unsigned long k, const char *d, const char *h) {
    (void)w; (void)m; (void)s; (void)k; (void)d; (void)h;
}
void ui_aviso_sem_cartao(int s) { (void)s; }
void ui_diag_atualizar(uint8_t e, int r, unsigned c, unsigned l) {
    (void)e; (void)r; (void)c; (void)l;
}
void ui_diag_atualizar_rede(const char *a, int b, int c, const char *d, int e,
                            unsigned long f, const char *g, int h, const char *i) {
    (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; (void)h; (void)i;
    anotar("diag selado=%s", g);
}

/* --- FreeRTOS / esp_timer --- */
void vTaskDelay(TickType_t t) { (void)t; }
void vTaskDelete(TaskHandle_t t) { (void)t; }
int xTaskCreate(void (*fn)(void *), const char *n, uint32_t p, void *a, unsigned pr,
                TaskHandle_t *s) {
    (void)fn; (void)n; (void)p; (void)a; (void)pr; (void)s; return 1;
}
uint32_t uxTaskGetStackHighWaterMark(TaskHandle_t t) { (void)t; return 4096; }
int64_t esp_timer_get_time(void) { return g_agora_us; }
/*
 * Ver stubs_host/esp_heap_caps.h: no host nao ha heap com capacidades e o
 * numero so tem significado no alvo. O que se prova aqui nao e a medicao, e o
 * TRANSPORTE dela — que os quatro numeros chegam ao cartao, cada um no seu
 * lugar. Por isso os quatro valores sao DISTINTOS e distintos entre INTERNAL e
 * DMA: com um 100000 para tudo, trocar interna por DMA na linha do log nao
 * mudava nada de observavel e o teste passava com os rotulos invertidos.
 */
size_t heap_caps_get_free_size(unsigned caps) {
    return caps == MALLOC_CAP_INTERNAL ? 4763 : 1103;
}
size_t heap_caps_get_minimum_free_size(unsigned caps) {
    return caps == MALLOC_CAP_INTERNAL ? 1955 : 91;
}

/*
 * --- Task Watchdog ---
 *
 * No-ops, e SEM contador, de proposito. As duas chamadas reais vivem dentro do
 * `while (1)` da `tarefa_coleta`, que este env nunca corre — o teste alcanca o
 * `manter_arquivo` e companhia, nao o laco infinito. Um contador aqui ficaria
 * sempre a zero e um TEST_ASSERT sobre ele seria verde por nao conseguir
 * falhar, que e exatamente o defeito que este projeto persegue.
 *
 * O timeout, o panico e o reinicio nao sao testaveis no host de forma nenhuma:
 * sao CONFIG_ESP_TASK_WDT_* do IDF. A prova deles esta no artefato compilado
 * (.pio/build/coletor) — ver a nota no sdkconfig.defaults.
 */
int esp_task_wdt_add(void *tarefa) { (void)tarefa; return ESP_OK; }
int esp_task_wdt_reset(void) { return ESP_OK; }

/*
 * #include do .c, como o test_arquivo_cauda faz: e o que da acesso ao
 * `manter_arquivo`, que e static — e static deve continuar, porque nada fora do
 * laco tem razao para lhe chamar.
 */
#include "app/coleta.c"

/* --------------------------------------------------------------------------
 * Ajudas
 * ----------------------------------------------------------------------- */

static void config_com(unsigned versao, const char *hub, size_t n_canais) {
    memset(&g_vigente, 0, sizeof g_vigente);
    g_vigente.config_version = versao;
    g_vigente.intervalo_leitura_s = 60;
    g_vigente.alarme_n = 3;
    strcpy(g_vigente.tz_offset, "-03:00");
    strcpy(g_vigente.coletor_id, "COL-TEST-01");
    strcpy(g_vigente.hub_id, hub);
    strcpy(g_vigente.cliente_id, "CLI-000123");
    strcpy(g_vigente.site_id, "SITE-0001");
    for (size_t i = 0; i < n_canais; i++) {
        g_vigente.canais[i].canal = (uint8_t)(i + 1);
        snprintf(g_vigente.canais[i].sensor_id, sizeof g_vigente.canais[i].sensor_id,
                 "SNR-%02u", (unsigned)(i + 1));
        strcpy(g_vigente.canais[i].unidade, "C");
        g_vigente.canais[i].cal_ganho = 1.0;
    }
    g_vigente.n_canais = n_canais;
}

/* Uma volta do laco, so a parte que decide sobre o arquivo. */
static void volta(const char *data) {
    snprintf(g_data, sizeof g_data, "%s", data);
    manter_arquivo(g_data, g_tem_data);
}

void setUp(void) {
    g_n_diario = 0;
    g_montado = 1;
    g_ret_abrir = 0;
    g_ret_selar = 0;
    g_ret_orfaos = 0;
    g_falhar_gravacao = 0;
    g_tem_data = 1;
    g_agora_us = 0;
    g_gancho_desmontar = NULL;
    g_partes_seladas = 0;
    g_total_selado = 0;
    g_ultima_origem[0] = '\0';
    g_status_leitura = "sensor_offline";
    g_valor_leitura = 0.0;
    s_recuperou_nesta_volta = 0;

    /* O estado do modulo em teste. Sao estaticos de ficheiro e sobrevivem entre
     * testes; zera-los aqui e o que torna cada teste independente. */
    memset(&s_cfg, 0, sizeof s_cfg);
    s_cfg_carregada = 0;
    s_cfg_dia[0] = '\0';
    memset(s_arq, 0, sizeof s_arq);
    s_arquivando = 0;
    s_ultimo_selado[0] = '\0';
    s_varreu_orfaos = 0;
    memset(s_estado, 0, sizeof s_estado);
    memset(s_alarme_desde, 0, sizeof s_alarme_desde);

    config_com(7, "HUB-A", 2);

    /* Como o arranque de verdade: e o coleta_iniciar que instala o gancho de
     * desmontagem, antes da tarefa existir. O xTaskCreate aqui e um no-op. */
    coleta_iniciar();
    g_n_diario = 0;
}
void tearDown(void) {}

/* --------------------------------------------------------------------------
 * Abrir, virar o dia, selar
 * ----------------------------------------------------------------------- */

void test_abre_os_dois_arquivos_do_dia(void) {
    volta("2026-07-30");
    TEST_ASSERT_TRUE(anotado("abrir 2026-07-30 leituras hub=HUB-A"));
    TEST_ASSERT_TRUE(anotado("abrir 2026-07-30 alarmes hub=HUB-A"));
    TEST_ASSERT_EQUAL_INT(1, s_arquivando);
    /* O dia comum nasce com origem "normal". Passar aqui uma origem anomala
     * poria um schema_version 4 num dia em que nada aconteceu — e a Task 5 e
     * que troca isto por um valor decidido. */
    TEST_ASSERT_EQUAL_STRING(FORMATO_ORIGEM_NORMAL, g_ultima_origem);
}

/* A viragem SELA primeiro. O arquivo_abrir fecha o descritor anterior sem selar,
 * portanto um abrir(dia_novo) directo abandonava o `.parcial` de ontem. */
void test_viragem_do_dia_sela_antes_de_abrir(void) {
    volta("2026-07-30");
    g_n_diario = 0;
    volta("2026-07-31");

    int i_selar = -1, i_abrir = -1;
    for (int i = 0; i < g_n_diario; i++) {
        if (i_selar < 0 && strcmp(g_diario[i], "selar 2026-07-30 leituras") == 0) i_selar = i;
        if (i_abrir < 0 && strncmp(g_diario[i], "abrir 2026-07-31", 16) == 0) i_abrir = i;
    }
    TEST_ASSERT_GREATER_OR_EQUAL_INT(0, i_selar);
    TEST_ASSERT_GREATER_OR_EQUAL_INT(0, i_abrir);
    TEST_ASSERT_TRUE(i_selar < i_abrir);
    TEST_ASSERT_TRUE(anotado("selar 2026-07-30 alarmes"));
}

/* O cartao como o incidente o deixou: a parte 1 do dia SELADA, com `total`
 * linhas declaradas no rodape dela. E o que o arquivo_abrir de verdade
 * encontra quando a placa reinicia com o mesmo dia no relogio. */
static void dia_com_parte1_selada(unsigned total) {
    g_partes_seladas = 1;
    g_total_selado = total;
}

/*
 * O incidente de 2026-08-01, virado teste de regressao. A placa mediu 10h26 e
 * gravou zero porque o dia estava selado e o s_dia_recusado a fez parar de
 * olhar para o cartao. Isto tem de continuar a falhar se alguem repuser a
 * recusa.
 *
 * A sequencia real: o dia selado as 03:28 pelo firmware de teste da T17, a
 * placa a reiniciar 34 s depois, e a partir dai `manter_arquivo` a sair antes
 * de sequer chegar ao cartao — 20 h 40 min e ~15 000 leituras que existiram e
 * nao estao em lugar nenhum, porque a telemetria MQTT vai com QoS 0 e sem
 * retencao.
 */
void test_incidente_2026_08_01_dia_selado_abre_parte_nova(void) {
    dia_com_parte1_selada(15000);
    volta("2026-08-01");

    /* (a) A parte NOVA nasceu — a 2, e nao a 1 por cima da que ja esta selada. */
    TEST_ASSERT_TRUE(anotado("abrir 2026-08-01 leituras hub=HUB-A"));
    TEST_ASSERT_TRUE(anotado("abrir 2026-08-01 alarmes hub=HUB-A"));
    TEST_ASSERT_EQUAL_UINT(2, s_arq[0].parte);
    TEST_ASSERT_EQUAL_UINT(2, s_arq[1].parte);

    /* (b) O `seq` continua do total da parte 1, em vez de recomecar em 1 e
     * colidir com a numeracao dela dentro do mesmo dia. */
    TEST_ASSERT_EQUAL_UINT(15001, s_arq[0].seq);

    /* (c) E o cabecalho assinado declara POR QUE esta parte existe. A pergunta
     * tem de ser feita antes de abrir: depois do arquivo_abrir a origem ja foi
     * para dentro do hdr_sig. */
    TEST_ASSERT_EQUAL_STRING(FORMATO_ORIGEM_POS_SELAGEM, g_ultima_origem);

    /* E fica RASTRO no cartao. O unico sinal que o incidente deixou foi um
     * ESP_LOGW no serial, uma vez, que ninguem estava a ver. */
    TEST_ASSERT_TRUE(anotado("evento: dia 2026-08-01 ja selado; abriu parte 2 (seq 15001)"));

    /*
     * E a placa CONTINUA a gravar. O defeito nao foi a primeira volta correr
     * mal: foi ela carimbar a recusa e nunca mais olhar para o cartao ate a
     * meia-noite. Duas voltas mais tem de encontrar o dia aberto — nem parado,
     * nem a reabrir de novo a cada ciclo.
     */
    volta("2026-08-01");
    volta("2026-08-01");
    TEST_ASSERT_EQUAL_INT(1, s_arquivando);
    TEST_ASSERT_EQUAL_INT(1, quantos("abrir 2026-08-01 leituras hub=HUB-A"));
}

/* A outra perna do mesmo `if`: um dia LIMPO continua a nascer com origem
 * "normal". Sem isto, trocar a condicao por um `1` fixo poria schema_version 4
 * em todo dia que nunca teve anomalia nenhuma, e ninguem acusava. */
void test_dia_sem_parte_selada_nasce_com_origem_normal(void) {
    volta("2026-08-01");
    TEST_ASSERT_EQUAL_STRING(FORMATO_ORIGEM_NORMAL, g_ultima_origem);
    TEST_ASSERT_EQUAL_UINT(1, s_arq[0].parte);
    TEST_ASSERT_FALSE(anotado("evento: dia 2026-08-01 ja selado; abriu parte 1 (seq 1)"));
}

/*
 * A pergunta "ha parte selada?" e feita com um modelo PREPARADO do instantaneo,
 * e nao com o `s_arq[0]` cru. Num arranque a frio o s_arq[0] esta a zeros, e um
 * nome montado com ids vazios e ilegal — a resposta saia "nao ha nada selado"
 * exatamente em cima do reinicio, que e o caso do incidente. O `hub=` no
 * diario e o que prova que os ids chegaram la.
 */
void test_pergunta_pelo_dia_selado_leva_a_identidade_do_instantaneo(void) {
    memset(s_arq, 0, sizeof s_arq);          /* como uma placa que acabou de arrancar */
    volta("2026-08-01");
    TEST_ASSERT_TRUE(anotado("tem_selado? 2026-08-01 hub=HUB-A"));
}

/* Sem os quatro ids do cadastro nao se sela prova em nome de ninguem. */
void test_sem_identidade_nao_abre_nada(void) {
    config_padrao_rdc15(&g_vigente);          /* o fallback nao tem identidade */
    volta("2026-07-30");
    TEST_ASSERT_EQUAL_INT(0, g_n_diario > 0 && strncmp(g_diario[0], "abrir", 5) == 0);
    TEST_ASSERT_EQUAL_INT(0, s_arquivando);
}

void test_sem_hora_nao_abre_nada(void) {
    g_tem_data = 0;
    volta("");
    TEST_ASSERT_EQUAL_INT(0, s_arquivando);
}

/* --------------------------------------------------------------------------
 * O congelamento do instantaneo
 * ----------------------------------------------------------------------- */

/*
 * O DEFEITO CRITICO da revisao, e ele nao precisa de reinicio nenhum.
 *
 * O congelamento estava preso ao `s_arquivando`, e o `largar_arquivos()` poe-no
 * a zero em tres sitios que NAO sao a viragem do dia: cartao desmontado, e as
 * duas falhas de gravacao. Bastava um fsync a falhar num sector mau para o
 * portao se abrir a meio do dia — e ai uma config nova com outro `hub_id`
 * criava um SEGUNDO ficheiro para o mesmo dia, com cabecalho novo e a cadeia a
 * recomecar em seq=1. O primeiro, com as linhas ja assinadas, ficava com um
 * nome que a varredura de orfaos — que monta os nomes a partir dos ids
 * CORRENTES — nunca mais consegue formar. Perdido para sempre.
 *
 * A prova esta no `hub=`: depois da falha, a reabertura tem de continuar a ser
 * HUB-A, ate a meia-noite.
 */
void test_falha_de_gravacao_nao_deixa_entrar_config_nova_no_mesmo_dia(void) {
    volta("2026-07-30");
    TEST_ASSERT_TRUE(anotado("abrir 2026-07-30 leituras hub=HUB-A"));

    /* Um fsync falhado: o coleta larga o dia para que a reabertura passe pelo
     * reparo de cauda. Nao e uma viragem. */
    largar_arquivos();
    TEST_ASSERT_EQUAL_INT(0, s_arquivando);

    /* O Odoo corrige o hub_id enquanto o ficheiro esta fechado. */
    config_com(8, "HUB-B", 2);
    g_n_diario = 0;
    volta("2026-07-30");

    TEST_ASSERT_TRUE(anotado("abrir 2026-07-30 leituras hub=HUB-A"));
    TEST_ASSERT_FALSE(anotado("abrir 2026-07-30 leituras hub=HUB-B"));
    TEST_ASSERT_EQUAL_UINT(7, s_cfg.config_version);
}

/* A mesma coisa pelo caminho do cartao: o gancho de desmontagem tambem larga. */
void test_cartao_removido_nao_deixa_entrar_config_nova_no_mesmo_dia(void) {
    volta("2026-07-30");
    TEST_ASSERT_NOT_NULL(g_gancho_desmontar);

    g_montado = 0;
    g_gancho_desmontar();                     /* como o armazenamento_reavaliar faz */
    config_com(8, "HUB-B", 2);
    volta("2026-07-30");                      /* sem cartao: nao abre */
    g_montado = 1;
    g_n_diario = 0;
    volta("2026-07-30");

    TEST_ASSERT_TRUE(anotado("abrir 2026-07-30 leituras hub=HUB-A"));
    TEST_ASSERT_FALSE(anotado("abrir 2026-07-30 leituras hub=HUB-B"));
}

/* E a outra metade: na viragem a config nova ENTRA. Sem isto o teste de cima
 * passaria num firmware que nunca adoptasse config nenhuma. */
void test_config_nova_entra_na_viragem_do_dia(void) {
    volta("2026-07-30");
    largar_arquivos();
    config_com(8, "HUB-B", 2);
    volta("2026-07-30");                      /* ainda HUB-A */
    g_n_diario = 0;
    volta("2026-07-31");

    TEST_ASSERT_TRUE(anotado("abrir 2026-07-31 leituras hub=HUB-B"));
    TEST_ASSERT_EQUAL_UINT(8, s_cfg.config_version);
}

/* Numa placa que nunca abriu ficheiro (sem cartao, sem hora, sem identidade) a
 * config nova nao pode ficar presa a espera de uma viragem que nao ha. */
void test_sem_dia_aberto_a_config_nova_entra_sempre(void) {
    g_montado = 0;
    volta("2026-07-30");
    TEST_ASSERT_EQUAL_UINT(7, s_cfg.config_version);
    config_com(8, "HUB-B", 2);
    volta("2026-07-30");
    TEST_ASSERT_EQUAL_UINT(8, s_cfg.config_version);
}

/* --------------------------------------------------------------------------
 * Falha de gravacao
 * ----------------------------------------------------------------------- */

/*
 * Uma falha de escrita larga o dia — isso nao mudou, e a razao continua a ser
 * a meia linha que o fprintf pode ter deixado no cartao. O que mudou e que
 * deixou de ESPERAR pela volta seguinte: sela o que ficou para tras e abre uma
 * parte nova na hora, com a causa declarada no cabecalho assinado.
 *
 * A ORDEM e o que importa: selar ANTES de abrir. A parte nova le o `hash_final`
 * do rodape da anterior para semear a cadeia — sem rodape o arquivo_abrir
 * recusa-se a abrir (nao inventa elo) e o dia parava na mesma, que era o
 * defeito.
 */
void test_falha_de_gravacao_sela_e_abre_parte_nova(void) {
    config_com(7, "HUB-A", 1);
    volta("2026-07-30");
    g_n_diario = 0;

    g_falhar_gravacao = 1;
    ciclo_de_leitura();

    int i_selar = -1, i_abrir = -1;
    for (int i = 0; i < g_n_diario; i++) {
        if (i_selar < 0 && strcmp(g_diario[i], "selar 2026-07-30 leituras") == 0) i_selar = i;
        if (i_abrir < 0 && strncmp(g_diario[i], "abrir 2026-07-30", 16) == 0) i_abrir = i;
    }
    TEST_ASSERT_GREATER_OR_EQUAL_INT(0, i_selar);
    TEST_ASSERT_GREATER_OR_EQUAL_INT(0, i_abrir);
    TEST_ASSERT_TRUE(i_selar < i_abrir);
    TEST_ASSERT_TRUE(anotado("selar 2026-07-30 alarmes"));

    /* A causa vai para o cabecalho assinado, e nao so para o log. */
    TEST_ASSERT_EQUAL_STRING(FORMATO_ORIGEM_FALHA_GRAV, g_ultima_origem);
    TEST_ASSERT_TRUE(anotado("evento: falha de gravacao em 2026-07-30; abrindo parte nova"));

    /* E o dia fica ABERTO: e essa a diferenca toda em relacao a largar e
     * esperar. */
    TEST_ASSERT_EQUAL_INT(1, s_arquivando);
}

/*
 * O portao da config TEM DE CONTINUAR FECHADO quando a reabertura tambem falha.
 *
 * O `selar_dia` limpa o `s_cfg_dia` porque para ele o dia acabou — e aqui nao
 * acabou. Sem repor, uma config nova com outro `hub_id` entrava a meio do dia e
 * criava um SEGUNDO arquivo para o mesmo dia; o primeiro, cheio de linhas
 * assinadas, ficava com um nome que a varredura de orfaos, que monta os nomes a
 * partir dos ids CORRENTES, nunca mais consegue formar. Perdido para sempre.
 * E o mesmo defeito critico que o comentario do s_cfg_dia descreve, por uma
 * porta nova.
 */
void test_falha_de_gravacao_com_reabertura_falhada_nao_deixa_entrar_config_nova(void) {
    config_com(7, "HUB-A", 1);
    volta("2026-07-30");

    g_falhar_gravacao = 1;
    g_ret_abrir = -1;                         /* a parte nova tambem nao abre */
    ciclo_de_leitura();
    TEST_ASSERT_EQUAL_INT(0, s_arquivando);

    g_falhar_gravacao = 0;
    g_ret_abrir = 0;
    config_com(8, "HUB-B", 1);
    g_n_diario = 0;
    volta("2026-07-30");

    TEST_ASSERT_TRUE(anotado("abrir 2026-07-30 leituras hub=HUB-A"));
    TEST_ASSERT_FALSE(anotado("abrir 2026-07-30 leituras hub=HUB-B"));
    TEST_ASSERT_EQUAL_UINT(7, s_cfg.config_version);
}

/* Um canal que le "ok" e ACIMA do limite: e o que faz o detector emitir evento
 * e portanto o que faz o ciclo chamar `gravar_alarme` logo a seguir ao
 * `gravar_leitura`, na MESMA iteracao — o par que revelou o defeito. Com
 * `alarme_n` a 1 nao ha histerese e a primeira avaliacao ja transiciona. */
static void canal_em_alarme(void) {
    config_com(7, "HUB-A", 1);
    g_vigente.alarme_n = 1;
    g_vigente.canais[0].tem_max = 1;
    g_vigente.canais[0].limite_max = 10.0;
    g_status_leitura = "ok";
    g_valor_leitura = 99.0;
}

/*
 * A SEGUNDA entrada em `falha_de_gravacao` na mesma iteracao.
 *
 * O `ciclo_de_leitura` avalia o `s_arquivando` UMA vez por canal e depois chama
 * os dois gravadores. Se a leitura falha, a recuperacao corre e o `abrir_dia`
 * tambem falha, o `preparar()` ja fez memset e a `data_atual` fica vazia — mas o
 * `gravar_alarme` corre a mesma, falha, e entra em `falha_de_gravacao` outra
 * vez, agora com o dia ja largado. Ai o `selar_dia` limpava o `s_cfg_dia` e a
 * reposicao escrevia "" por cima: o portao da config abria a meio do dia, que e
 * o defeito que o teste ao lado celebra ter fechado.
 *
 * O teste ao lado nao apanha isto porque o canal dele nunca alarma: o stub do
 * leitor devolve `sensor_offline` e o detector nao emite evento nenhum. Passava
 * por acidente de configuracao.
 */
void test_alarme_no_mesmo_ciclo_nao_abre_o_portao_da_config(void) {
    canal_em_alarme();
    volta("2026-07-30");
    TEST_ASSERT_EQUAL_INT(1, s_arquivando);

    g_falhar_gravacao = 1;
    g_ret_abrir = -1;                         /* a parte nova tambem nao abre */
    ciclo_de_leitura();

    /* Sem o evento de alarme este teste nao prova nada — fixa-o. */
    TEST_ASSERT_EQUAL_INT(1, s_estado[0].em_alarme);
    TEST_ASSERT_EQUAL_STRING("2026-07-30", s_cfg_dia);

    /* E a prova de que o portao continua fechado, e nao so que a string ficou
     * bonita: config nova com outro hub_id nao pode entrar. */
    g_falhar_gravacao = 0;
    g_ret_abrir = 0;
    config_com(8, "HUB-B", 1);
    g_n_diario = 0;
    volta("2026-07-30");
    TEST_ASSERT_TRUE(anotado("abrir 2026-07-30 leituras hub=HUB-A"));
    TEST_ASSERT_FALSE(anotado("abrir 2026-07-30 leituras hub=HUB-B"));
}

/*
 * UMA parte nova por volta, e nao uma por linha.
 *
 * O `gravar_leitura` corre por CANAL. Sem a trava, um cartao que recusa toda
 * escrita paga uma selagem + uma parte nova a cada linha: com 16 canais o teto
 * de 99 partes queima em ~7 voltas e o coletor fica mudo ate a meia-noite —
 * o incidente outra vez, por outra porta. E sao dois fopen do log por linha
 * falhada, que e o que o aviso do eventos.h proibe.
 */
void test_uma_parte_nova_por_volta_e_nao_uma_por_linha(void) {
    config_com(7, "HUB-A", 8);
    volta("2026-07-30");
    g_n_diario = 0;

    g_falhar_gravacao = 1;
    ciclo_de_leitura();

    TEST_ASSERT_EQUAL_INT(1, quantos("abrir 2026-07-30 leituras hub=HUB-A"));
    TEST_ASSERT_EQUAL_INT(1, quantos("evento: falha de gravacao em 2026-07-30; abrindo parte nova"));
    /* Depois da segunda falha o dia fica largado, e ai os canais seguintes nem
     * chegam a tentar gravar — e o `manter_arquivo` da volta seguinte que
     * reabre. */
    TEST_ASSERT_EQUAL_INT(0, s_arquivando);
}

/* --------------------------------------------------------------------------
 * Varredura de orfaos
 * ----------------------------------------------------------------------- */

void test_varre_orfaos_uma_vez_no_arranque(void) {
    volta("2026-07-30");
    volta("2026-07-30");
    TEST_ASSERT_EQUAL_INT(1, quantos("varrer 2026-07-30 hub=HUB-A"));
}

/*
 * I2 da revisao. Uma selagem falhada larga o dia na mesma e o `preparar()`
 * apaga a `data_atual`, portanto a data de ontem fica esquecida — e como o
 * `s_varreu_orfaos` ja esta a 1, ninguem volta a procurar por ela neste
 * arranque. O dia por selar so seria apanhado no reinicio seguinte, se houvesse.
 */
void test_selagem_falhada_reagenda_a_varredura(void) {
    volta("2026-07-30");
    g_ret_selar = -1;
    g_n_diario = 0;
    volta("2026-07-31");
    TEST_ASSERT_EQUAL_INT(1, quantos("varrer 2026-07-31 hub=HUB-A"));
}

/* A outra metade do I2: o cartao arrancado a meio da varredura deixa uma
 * contagem parcial >= 0, que ficava latched como "ja varri". */
void test_cartao_reinserido_reagenda_a_varredura(void) {
    volta("2026-07-30");
    g_montado = 0;
    g_gancho_desmontar();
    volta("2026-07-30");
    g_montado = 1;
    g_n_diario = 0;
    volta("2026-07-30");
    TEST_ASSERT_EQUAL_INT(1, quantos("varrer 2026-07-30 hub=HUB-A"));
}

/* --------------------------------------------------------------------------
 * Canais e vidro
 * ----------------------------------------------------------------------- */

/* Descer de 16 canais para 2 nao pode deixar 14 tiles congelados no ultimo
 * valor, nem um alarme aceso num sensor que ja nao existe. */
void test_troca_de_canais_limpa_o_vidro_antes_de_registar(void) {
    config_com(7, "HUB-A", 3);
    volta("2026-07-30");
    TEST_ASSERT_TRUE(anotado("ui+ SNR-03"));

    largar_arquivos();
    config_com(8, "HUB-A", 1);
    g_n_diario = 0;
    volta("2026-07-31");

    int i_limpar = -1, i_registar = -1;
    for (int i = 0; i < g_n_diario; i++) {
        if (i_limpar < 0 && strcmp(g_diario[i], "ui-limpar") == 0) i_limpar = i;
        if (i_registar < 0 && strcmp(g_diario[i], "ui+ SNR-01") == 0) i_registar = i;
    }
    TEST_ASSERT_GREATER_OR_EQUAL_INT(0, i_limpar);
    TEST_ASSERT_TRUE(i_limpar < i_registar);
    TEST_ASSERT_FALSE(anotado("ui+ SNR-03"));
    /* O alarme do canal que desapareceu tem de ser escondido, senao a faixa
     * vermelha fica no vidro para sempre — o laco so esconde os canais que
     * ainda estao na tabela. */
    TEST_ASSERT_TRUE(anotado("alarme- SNR-03"));
}

/* Sem identidade o valor que sai do fallback e a contagem crua do ADC
 * comparada com 18-22 C. Nao e leitura: nao alarma, nao publica, nao grava. */
void test_sem_identidade_o_vidro_diz_por_configurar(void) {
    config_padrao_rdc15(&g_vigente);
    volta("2026-07-30");
    g_n_diario = 0;
    ciclo_de_leitura();
    TEST_ASSERT_TRUE(anotado("ui= SNR-PADRAO-01 por_configurar"));
    TEST_ASSERT_FALSE(anotado("telemetria"));
}

/*
 * A segunda saida da heap: a linha periodica no eventos.log. E a que sobrevive
 * a morte da rede — no incidente de 2026-08-02 o MQTT calou-se as 17:04 e o
 * cartao continuou a aceitar linhas ate as 18:45.
 *
 * Os numeros sao os do stub la em cima, quatro valores distintos: se a interna
 * e a DMA trocarem de lugar na linha, ou se o `min` sair no lugar do livre,
 * esta comparacao byte a byte acusa. E o log tecnico, nao e contrato de
 * ninguem — por isso leva os QUATRO, ao contrario do payload retido.
 */
void test_heap_vai_para_o_cartao_com_os_quatro_numeros(void) {
    int64_t proximo = 0;
    registrar_heap_no_cartao(0, &proximo);
    TEST_ASSERT_TRUE(anotado("evento: heap int 4763 (min 1955), DMA 1103 (min 91)"));
}

/*
 * Guard: o `agora < *proximo`. Sem ele a linha saia a cada volta do laco (1 s)
 * ou, na melhor das hipoteses, a cada batimento (30 s) — dois fopen por linha
 * num cartao cujo CS mora atras do expansor I2C, e o teto de 256 KB rodado em
 * menos de um dia, apagando o comeco da propria degradacao que se quer ver.
 *
 * Os degraus sao literais de proposito, e nao HEAP_LOG_US: assim o teste fixa
 * TAMBEM o valor do intervalo. Escrito com a constante, baixa-la para 30 s
 * passava sem uma assercao vermelha.
 */
void test_heap_no_cartao_respeita_os_cinco_minutos(void) {
    int64_t proximo = 0;
    registrar_heap_no_cartao(0, &proximo);
    TEST_ASSERT_EQUAL_INT(1, g_n_diario);

    registrar_heap_no_cartao(30 * 1000000LL, &proximo);   /* um batimento depois */
    registrar_heap_no_cartao(299 * 1000000LL, &proximo);  /* um segundo antes da hora */
    TEST_ASSERT_EQUAL_INT(1, g_n_diario);

    registrar_heap_no_cartao(300 * 1000000LL, &proximo);
    TEST_ASSERT_EQUAL_INT(2, g_n_diario);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_abre_os_dois_arquivos_do_dia);
    RUN_TEST(test_viragem_do_dia_sela_antes_de_abrir);
    RUN_TEST(test_incidente_2026_08_01_dia_selado_abre_parte_nova);
    RUN_TEST(test_dia_sem_parte_selada_nasce_com_origem_normal);
    RUN_TEST(test_pergunta_pelo_dia_selado_leva_a_identidade_do_instantaneo);
    RUN_TEST(test_sem_identidade_nao_abre_nada);
    RUN_TEST(test_sem_hora_nao_abre_nada);
    RUN_TEST(test_falha_de_gravacao_sela_e_abre_parte_nova);
    RUN_TEST(test_falha_de_gravacao_com_reabertura_falhada_nao_deixa_entrar_config_nova);
    RUN_TEST(test_alarme_no_mesmo_ciclo_nao_abre_o_portao_da_config);
    RUN_TEST(test_uma_parte_nova_por_volta_e_nao_uma_por_linha);
    RUN_TEST(test_falha_de_gravacao_nao_deixa_entrar_config_nova_no_mesmo_dia);
    RUN_TEST(test_cartao_removido_nao_deixa_entrar_config_nova_no_mesmo_dia);
    RUN_TEST(test_config_nova_entra_na_viragem_do_dia);
    RUN_TEST(test_sem_dia_aberto_a_config_nova_entra_sempre);
    RUN_TEST(test_varre_orfaos_uma_vez_no_arranque);
    RUN_TEST(test_selagem_falhada_reagenda_a_varredura);
    RUN_TEST(test_cartao_reinserido_reagenda_a_varredura);
    RUN_TEST(test_troca_de_canais_limpa_o_vidro_antes_de_registar);
    RUN_TEST(test_sem_identidade_o_vidro_diz_por_configurar);
    RUN_TEST(test_heap_vai_para_o_cartao_com_os_quatro_numeros);
    RUN_TEST(test_heap_no_cartao_respeita_os_cinco_minutos);
    return UNITY_END();
}
