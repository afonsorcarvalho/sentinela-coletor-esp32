/*
 * Agente de configuracao. O esquema da mensagem esta no config_agente.h, junto
 * do nome do ficheiro do lado do Odoo que tem de o produzir.
 *
 * Este ficheiro tem duas metades. A de cima e PURA — parse, validacao, regra de
 * versao e fallback — e compila no host, que e onde e testada
 * (test/test_config). A de baixo vive atras de #ifdef ESP_PLATFORM: NVS, MQTT e
 * relogio, que no host nao existem. A divisao nao e estetica: o texto que vem
 * de fora e o que precisa de testes, e uma dependencia do IDF neste ficheiro
 * tirava-lhos a todos.
 */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"

#include "contrato/formato.h"
#include "rede/config_agente.h"

/* ============================ metade pura ============================== */

/*
 * As mesmas regras do validar_segmento_path do contrato/formato.py. Vale para
 * os QUATRO ids que formam caminho: nome do ficheiro no cartao e caminho no
 * servidor. O formato_identificador_valido (que ja recusa '|', '\n' e '\r') e
 * o piso comum a todos os campos; isto e o que se soma para os que viram
 * caminho.
 */
/*
 * ANTES do cJSON, e por isso e que existe: o cJSON recursa uma moldura por
 * nivel de '[' ou '{' e nao precisa que eles fechem. Duzentos bytes de '[' num
 * topico RETIDO davam ~29 kB de pilha no host e, na tarefa do esp-mqtt (6144
 * bytes), um panico -> reinicio -> o broker reentrega a mensagem retida ->
 * ciclo, ate alguem limpar o topico. O CJSON_NESTING_LIMIT do proprio cJSON e
 * 1000, cerca de 15x tarde de mais para servir de guarda aqui.
 *
 * Conta parenteses dentro de strings tambem. E deliberado: e uma varredura de
 * bytes sem estado, e um identificador com nove '[' seguidos nao existe em
 * cadastro nenhum. Errar por excesso de recusa aqui e barato; errar por defeito
 * e o interruptor remoto.
 */
#define CONFIG_PROF_MAX 8 /* o esquema mais fundo tem 5: raiz>canais>canal>map>in */

static int profundidade_ok(const char *json, size_t len) {
    int prof = 0;
    for (size_t i = 0; i < len; i++) {
        char c = json[i];
        if (c == '[' || c == '{') {
            if (++prof > CONFIG_PROF_MAX) return 0;
        } else if ((c == ']' || c == '}') && prof > 0) {
            prof--;
        }
    }
    return 1;
}

/* `[+-]HH:MM`, a forma que o cabecalho canonico assinado leva. O validador do
 * servidor NAO confere formato nenhum nos valores do cabecalho, portanto um
 * "BANANAS" aqui produz um dia inteiro selado sem ancora de tempo — e para uma
 * trilha de auditoria esse campo e o ponto todo. */
static int tz_valido(const char *s) {
    if (strlen(s) != 6) return 0;
    if (s[0] != '+' && s[0] != '-') return 0;
    if (s[3] != ':') return 0;
    const int digitos[] = {1, 2, 4, 5};
    for (size_t i = 0; i < 4; i++) {
        char c = s[digitos[i]];
        if (c < '0' || c > '9') return 0;
    }
    return 1;
}

static int segmento_valido(const char *s) {
    if (!s[0]) return 0;
    if (strcmp(s, ".") == 0 || strcmp(s, "..") == 0) return 0;
    if (strchr(s, '/') || strchr(s, '\\')) return 0;
    return formato_identificador_valido(s);
}

/*
 * Copia uma chave de texto para um campo de tamanho fixo.
 *
 * Ausente ou `null` -> string vazia. O `null` nao e um erro: o serializador do
 * Odoo emite None em `area_id` e `tipo_medida` quando a relacao esta vazia, e
 * o que nao pode acontecer e "(null)" acabar dentro de uma linha assinada.
 *
 * Devolve -1 se o valor existe e nao e texto, se tem '|'/'\n'/'\r', ou se NAO
 * CABE. Nao truncar e deliberado: meia identidade num cabecalho assinado e pior
 * do que config nenhuma.
 *
 * Um NUL embutido (`"AB\u0000|X"`) corta a string em "AB": o cJSON decodifica-o
 * para dentro do buffer e o strlen para ai. E SEGURO — tudo a jusante para no
 * mesmo sitio, incluindo a validacao de caracteres — mas o id selado deixa de
 * ser o do cadastro. Nao ha como distinguir isto sem o comprimento decodificado,
 * que o cJSON nao expoe para strings.
 */
static int texto(const cJSON *obj, const char *chave, char *dest, size_t max) {
    dest[0] = '\0';
    const cJSON *it = cJSON_GetObjectItemCaseSensitive(obj, chave);
    if (!it || cJSON_IsNull(it)) return 0;
    if (!cJSON_IsString(it) || !it->valuestring) return -1;
    if (strlen(it->valuestring) >= max) return -1;
    if (!formato_identificador_valido(it->valuestring)) return -1;
    strcpy(dest, it->valuestring);
    return 0;
}

/*
 * Numero opcional. `presente` distingue "ausente" de "zero" — e a distincao que
 * decide se ha gate de plausibilidade ou limiar de alarme desse lado.
 * Devolve -1 so se a chave existe e nao e numero.
 */
static int numero(const cJSON *obj, const char *chave, double *valor, int *presente) {
    *presente = 0;
    const cJSON *it = cJSON_GetObjectItemCaseSensitive(obj, chave);
    if (!it || cJSON_IsNull(it)) return 0;
    if (!cJSON_IsNumber(it)) return -1;
    /* `1e999` e infinito, nao um numero grande, e o cJSON aceita-o. Um `inf`
     * em `ganho` ou em `limite_*` sela um coeficiente sem significado num
     * ficheiro que valida na mesma. Uma verificacao aqui fecha a classe toda
     * (ganho, offset, faixa_*, limite_*, alarme_margem) num sitio so. */
    if (!isfinite(it->valuedouble)) return -1;
    *valor = it->valuedouble;
    *presente = 1;
    return 0;
}

/* Par [a,b] de um `map`. Devolve -1 se nao for um array de dois numeros. */
static int par(const cJSON *obj, const char *chave, double *saida) {
    const cJSON *arr = cJSON_GetObjectItemCaseSensitive(obj, chave);
    if (!cJSON_IsArray(arr) || cJSON_GetArraySize(arr) != 2) return -1;
    for (int i = 0; i < 2; i++) {
        const cJSON *v = cJSON_GetArrayItem(arr, i);
        if (!cJSON_IsNumber(v)) return -1;
        saida[i] = v->valuedouble;
    }
    return 0;
}

static int parse_canal(const cJSON *j, canal_cfg_t *k) {
    memset(k, 0, sizeof *k);
    k->cal_ganho = 1.0;

    double v;
    int tem;

    if (numero(j, "ch", &v, &tem) != 0 || !tem) return -1;
    if (v < 1 || v > 255) return -1;
    k->canal = (uint8_t)v;

    if (texto(j, "sensor_id", k->sensor_id, sizeof k->sensor_id) != 0) return -1;
    /* Sem sensor_id nao ha coluna que identifique a leitura no arquivo — e a
     * unica string do canal que nao pode faltar. */
    if (!k->sensor_id[0]) return -1;
    if (texto(j, "area_id", k->area_id, sizeof k->area_id) != 0) return -1;
    if (texto(j, "tipo_medida", k->tipo_medida, sizeof k->tipo_medida) != 0) return -1;
    if (texto(j, "unidade", k->unidade, sizeof k->unidade) != 0) return -1;
    if (texto(j, "protocolo_origem", k->protocolo_origem,
              sizeof k->protocolo_origem) != 0) return -1;

    /* `map` so vem quando usa_map. Ausente = sem escala, e nao escala 0..0. */
    const cJSON *map = cJSON_GetObjectItemCaseSensitive(j, "map");
    if (map && !cJSON_IsNull(map)) {
        if (!cJSON_IsObject(map)) return -1;
        if (par(map, "in", k->map_in) != 0) return -1;
        if (par(map, "out", k->map_out) != 0) return -1;
        k->tem_map = 1;
    }

    if (numero(j, "faixa_min", &k->faixa_min, &k->tem_faixa_min) != 0) return -1;
    if (numero(j, "faixa_max", &k->faixa_max, &k->tem_faixa_max) != 0) return -1;

    /* `filtro` so vem quando filtro_tipo != none. Um tipo que este firmware nao
     * conhece deixa alpha a 0 (EWMA desligado) em vez de recusar a config: o
     * filtro nao entra em nenhuma linha assinada, e recusar tudo por causa dele
     * tiraria os limiares a um coletor por uma chave que nem le. */
    const cJSON *filtro = cJSON_GetObjectItemCaseSensitive(j, "filtro");
    if (filtro && !cJSON_IsNull(filtro)) {
        if (!cJSON_IsObject(filtro)) return -1;
        char tipo[16];
        if (texto(filtro, "tipo", tipo, sizeof tipo) != 0) return -1;
        double alpha = 0;
        if (numero(filtro, "alpha", &alpha, &tem) != 0) return -1;
        if (strcmp(tipo, "ewma") == 0) {
            if (tem && (alpha <= 0.0 || alpha > 1.0)) return -1;
            k->alpha = tem ? alpha : 0.0;
        }
    }

    /* `calibracao` vem sempre, mas o default neutro tem de estar aqui na mesma:
     * um coletor sem calibracao mede na mesma, com ganho 1 e offset 0. */
    const cJSON *cal = cJSON_GetObjectItemCaseSensitive(j, "calibracao");
    if (cal && !cJSON_IsNull(cal)) {
        if (!cJSON_IsObject(cal)) return -1;
        if (numero(cal, "cert_ver", &v, &tem) != 0) return -1;
        /* A gama tem de estar aqui e nao so no `isfinite`: converter um double
         * fora da gama do int e comportamento INDEFINIDO (com 1e30 o UBSan
         * acusa e sai -2147483648), e este valor vai para uma coluna da linha
         * assinada — um numero de certificado que ninguem emitiu. */
        if (tem) {
            if (v < 0 || v > 65535) return -1;
            k->cert_ver = (int)v;
        }
        if (numero(cal, "ganho", &v, &tem) != 0) return -1;
        if (tem) k->cal_ganho = v;
        if (numero(cal, "offset", &v, &tem) != 0) return -1;
        if (tem) k->cal_offset = v;
    }

    /* Os limiares NAO vem do serializador de canais do Odoo (vivem no modelo
     * alarm_threshold). Ficam aqui como chaves opcionais de topo do canal, a
     * espera do join que o publicador por coletor tem de fazer. */
    if (numero(j, "limite_min", &k->limite_min, &k->tem_min) != 0) return -1;
    if (numero(j, "limite_max", &k->limite_max, &k->tem_max) != 0) return -1;

    /* `registro` so serve ao driver `generico`; o N4AIB16 desta placa nao o usa.
     * Ignorado de proposito — recusar seria recusar um cadastro legitimo. */
    return 0;
}

int config_parse(const char *json, size_t len, config_t *saida) {
    if (!json || !saida || len == 0 || len > CONFIG_JSON_MAX) return -1;
    if (!profundidade_ok(json, len)) return -1;

    /*
     * Zerar ANTES de parsear, e nao no ramo de sucesso. Assim `saida` fica sem
     * identidade nenhuma em QUALQUER caminho de erro, incluindo o do JSON que
     * nem chega a abrir. Isto foi uma mutacao a falhar: com o memset la dentro,
     * um `nova` estatico guardava a ULTIMA config boa e o teste de "lixo nao
     * substitui a vigente" passava por copiar de volta uma config valida — ou
     * seja, nao provava nada.
     */
    memset(saida, 0, sizeof *saida);

    cJSON *raiz = cJSON_ParseWithLength(json, len);
    if (!raiz) return -1;

    int erro = -1;
    do {
        /* Sem teste explicito de "e um objecto": um array ou um escalar de topo
         * nao tem `config_version` nenhuma (o cJSON so devolve membros de
         * objectos), e a ausencia dela ja derruba o parse. A guarda existiu e
         * foi apagada depois de uma mutacao mostrar que nao mudava um unico
         * resultado — o teste do caso continua la (test_topo_que_nao_e_objecto).
         */
        saida->intervalo_leitura_s = 60;
        saida->alarme_n = 3;
        strcpy(saida->tz_offset, "-03:00");

        double v;
        int tem;

        /* O unico campo cuja ausencia derruba o parse: sem versao nao ha como
         * decidir se esta config e mais nova do que a vigente. */
        if (numero(raiz, "config_version", &v, &tem) != 0 || !tem) break;
        if (v < 0 || v > 4294967295.0) break;
        saida->config_version = (unsigned)v;

        if (texto(raiz, "coletor_id", saida->coletor_id, sizeof saida->coletor_id) != 0) break;
        if (texto(raiz, "hub_id", saida->hub_id, sizeof saida->hub_id) != 0) break;
        if (texto(raiz, "cliente_id", saida->cliente_id, sizeof saida->cliente_id) != 0) break;
        if (texto(raiz, "site_id", saida->site_id, sizeof saida->site_id) != 0) break;
        if (!segmento_valido(saida->coletor_id) || !segmento_valido(saida->hub_id) ||
            !segmento_valido(saida->cliente_id) || !segmento_valido(saida->site_id)) break;

        /* Ausente ou vazio fica no default; presente tem de ter a forma certa. */
        char tz[sizeof saida->tz_offset];
        if (texto(raiz, "timezone_offset", tz, sizeof tz) != 0) break;
        if (tz[0]) {
            if (!tz_valido(tz)) break;
            /*
             * SO "-03:00", e isto e uma recusa deliberada de um valor que o
             * esquema permite.
             *
             * Este campo entra no cabecalho ASSINADO, mas nao chega ao relogio:
             * o relogio.c tem o fuso fixo em TZ_COLETOR ("<-03>3") e e de la que
             * sai o offset carimbado em CADA LINHA. Um cadastro com "-05:00"
             * produzia um ficheiro cujo cabecalho declara -05:00 e cujas linhas
             * dizem todas -03:00 — e o validador do servidor e puramente
             * criptografico, portanto aceitava-o. Uma hora errada numa trilha de
             * auditoria e a pior avaria que este sistema tem, e a unica coisa
             * pior do que ela e uma hora errada que valida.
             *
             * Recusar aqui falha ALTO, no cadastro, em vez de baixo e calado na
             * prova. Levantar isto exige primeiro passar o fuso da config ao
             * relogio.c — esta no TODO.md.
             */
            if (strcmp(tz, "-03:00") != 0) break;
            strcpy(saida->tz_offset, tz);
        }

        if (numero(raiz, "intervalo_leitura_s", &v, &tem) != 0) break;
        if (tem) {
            if (v < 1 || v > 86400) break;
            saida->intervalo_leitura_s = (unsigned)v;
        }
        if (numero(raiz, "alarme_n", &v, &tem) != 0) break;
        if (tem) {
            /* N=0 fazia o detector disparar a primeira amostra fora do limite,
             * que e exactamente a histerese que ele existe para dar. */
            if (v < 1 || v > 255) break;
            saida->alarme_n = (unsigned)v;
        }
        if (numero(raiz, "alarme_margem", &saida->alarme_margem, &tem) != 0) break;

        const cJSON *canais = cJSON_GetObjectItemCaseSensitive(raiz, "canais");
        if (canais && !cJSON_IsNull(canais)) {
            if (!cJSON_IsArray(canais)) break;
            int n = cJSON_GetArraySize(canais);
            /* Recusar em vez de cortar: um canal truncado em silencio e um
             * sensor que deixa de ser registado sem ninguem dar por isso. */
            if (n > CONFIG_MAX_CANAIS) break;
            int mau = 0;
            for (int i = 0; i < n; i++) {
                const cJSON *c = cJSON_GetArrayItem(canais, i);
                if (!cJSON_IsObject(c) || parse_canal(c, &saida->canais[i]) != 0) {
                    mau = 1;
                    break;
                }
                /* `ch` repetido sao duas transaccoes Modbus e duas linhas por
                 * ciclo para uma so entrada fisica. O(n^2) com n<=16. */
                for (int k = 0; k < i; k++) {
                    if (saida->canais[k].canal == saida->canais[i].canal) {
                        mau = 1;
                        break;
                    }
                }
                if (mau) break;
            }
            if (mau) break;
            saida->n_canais = (size_t)n;
        }

        erro = 0;
    } while (0);

    cJSON_Delete(raiz);
    return erro;
}

int config_aplicar(config_t *vigente, const char *json, size_t len,
                   const char *coletor_esperado) {
    /*
     * ponytail: estatico e nao na pilha. Um config_t sao ~5 kB e isto corre na
     * tarefa do cliente MQTT, cuja pilha nao e nossa. So o callback de config
     * chama isto, e ele e sempre a mesma tarefa — se algum dia houver um
     * segundo chamador noutra, este `static` precisa de trava.
     */
    static config_t nova;

    if (!vigente) return -1;
    if (config_parse(json, len, &nova) != 0) return -1;
    /* Antes da regra de versao: uma config de outro coletor com versao alta nao
     * pode sequer chegar a competir com a nossa. */
    if (!coletor_esperado || !coletor_esperado[0] ||
        strcmp(nova.coletor_id, coletor_esperado) != 0) {
        return CONFIG_ERRO_OUTRO_COLETOR;
    }
    /* A vigente so cai depois de a nova estar inteira e validada. */
    if (nova.config_version <= vigente->config_version) return -2;
    *vigente = nova;
    return 0;
}

static void canal_padrao(canal_cfg_t *k, uint8_t ch, const char *sensor,
                         const char *area, const char *tipo, const char *unidade,
                         int tem_min, double lmin, int tem_max, double lmax) {
    memset(k, 0, sizeof *k);
    k->canal = ch;
    strcpy(k->sensor_id, sensor);
    strcpy(k->area_id, area);
    strcpy(k->tipo_medida, tipo);
    strcpy(k->unidade, unidade);
    strcpy(k->protocolo_origem, "4-20ma");
    k->cal_ganho = 1.0;
    k->tem_min = tem_min; k->limite_min = lmin;
    k->tem_max = tem_max; k->limite_max = lmax;
}

void config_padrao_rdc15(config_t *c) {
    memset(c, 0, sizeof *c);
    c->config_version = 0;
    c->intervalo_leitura_s = 60;
    c->alarme_n = 3;
    c->alarme_margem = 0.0;
    strcpy(c->tz_offset, "-03:00");

    /*
     * RDC 15 (CME): expurgo 18-22 C, preparo e esterilizacao 20-24 C, pressao
     * diferencial minima 2,5 Pa. Sem `map` e sem faixa: nao se sabe que
     * transdutor esta ligado, e inventar uma escala daria numeros errados com
     * ar de certos. Isto serve para NAO ficar sem limiar; nao substitui o
     * cadastro.
     */
    canal_padrao(&c->canais[0], 1, "SNR-PADRAO-01", "AREA-EXPURGO",
                 "temperatura", "C", 1, 18.0, 1, 22.0);
    canal_padrao(&c->canais[1], 2, "SNR-PADRAO-02", "AREA-PREPARO",
                 "temperatura", "C", 1, 20.0, 1, 24.0);
    canal_padrao(&c->canais[2], 3, "SNR-PADRAO-03", "AREA-ESTERILIZACAO",
                 "temperatura", "C", 1, 20.0, 1, 24.0);
    canal_padrao(&c->canais[3], 4, "SNR-PADRAO-04", "AREA-EXPURGO",
                 "pressao_diferencial", "Pa", 1, 2.5, 0, 0.0);
    c->n_canais = 4;
}

int config_identidade_completa(const config_t *c) {
    return c->coletor_id[0] && c->hub_id[0] && c->cliente_id[0] && c->site_id[0] ? 1 : 0;
}

/* ====================== metade que precisa do alvo ===================== */
#ifdef ESP_PLATFORM

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "nvs.h"

#include "rede/mqtt_cliente.h"
#include "rede/wifi.h"

static const char *TAG = "config";

#define NVS_NAMESPACE "coletor"
#define NVS_CHAVE_CONFIG "config"

/*
 * A vigente vive so aqui, e nao na metade pura, porque so aqui ha trava.
 *
 * A trava existe por causa de uma corrida que hoje e benigna e amanha nao e: o
 * `*vigente = nova` sao 4 968 bytes copiados pela tarefa do esp-mqtt. Quem le
 * so a versao le um `unsigned` alinhado e nao ve nada partido; quem vier a ler
 * `canais[]`/`n_canais` da tarefa de coleta apanharia, uma vez por muitas, meia
 * tabela velha e meia nova. Por isso nao ha nenhum getter que devolva ponteiro:
 * quem quiser a config leva uma COPIA tirada debaixo da trava.
 */
static config_t s_vigente;
static int s_iniciada;
static SemaphoreHandle_t s_trava;

static void travar(void) {
    if (s_trava) xSemaphoreTake(s_trava, portMAX_DELAY);
}
static void destravar(void) {
    if (s_trava) xSemaphoreGive(s_trava);
}

unsigned config_versao_aplicada(void) {
    travar();
    unsigned v = s_vigente.config_version;
    destravar();
    return v;
}

void config_copiar_vigente(config_t *destino) {
    travar();
    *destino = s_vigente;
    destravar();
}

int config_salvar_nvs(const config_t *c, const char *json, size_t len) {
    if (!c || !json || len == 0 || len > CONFIG_JSON_MAX) return -1;

    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h) != ESP_OK) return -1;

    /* So o blob. A versao NAO vai numa chave a parte: ela ja esta no JSON, e
     * quem arranca le-a de la ao re-parsear. Dois sitios com o mesmo numero e
     * um sitio a poder discordar do outro, mais uma entrada num namespace que
     * ja guarda a chave privada. */
    esp_err_t e = nvs_set_blob(h, NVS_CHAVE_CONFIG, json, len);
    if (e == ESP_OK) e = nvs_commit(h);
    nvs_close(h);

    if (e != ESP_OK) {
        /*
         * NUNCA nvs_flash_erase aqui. Este namespace guarda `ec_priv`, a chave
         * privada do aparelho, que nao se recupera: apagar a particao para
         * arranjar espaco custaria a identidade e deixaria sem prova tudo o que
         * ja foi assinado. Um NVS cheio falha alto e fica assim.
         */
        ESP_LOGE(TAG, "gravar config (%u bytes): %s — a vigente so vive em RAM",
                 (unsigned)len, esp_err_to_name(e));
        return -1;
    }
    ESP_LOGI(TAG, "config v%u gravada (%u bytes)", c->config_version, (unsigned)len);
    return 0;
}

int config_carregar_nvs(config_t *c) {
    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &h) != ESP_OK) return -1;

    size_t tam = 0;
    if (nvs_get_blob(h, NVS_CHAVE_CONFIG, NULL, &tam) != ESP_OK || tam == 0 ||
        tam > CONFIG_JSON_MAX) {
        nvs_close(h);
        return -1;
    }
    /* Do heap e nao estatico: ate 8 kB usados uma vez no arranque. */
    char *buf = malloc(tam);
    if (!buf) {
        nvs_close(h);
        return -1;
    }
    esp_err_t e = nvs_get_blob(h, NVS_CHAVE_CONFIG, buf, &tam);
    nvs_close(h);

    /* Re-parseia em vez de repor uma struct gravada: e a mesma validacao da
     * entrada, portanto um blob que este firmware ja nao aceita nao volta a
     * ficar em vigor so por estar gravado. */
    int r = (e == ESP_OK) ? config_parse(buf, tam, c) : -1;
    free(buf);

    /* A MESMA comparacao do ao_config, e pela mesma razao. O blob foi aceite
     * quando chegou, mas o coletor_id do bootstrap pode ter sido mudado no
     * painel desde entao — e ai a config gravada passa a ser de outro aparelho.
     * Sem isto o arranque seguinte selava prova em nome desse outro, em
     * silencio, sem que o broker chegasse a ser consultado. */
    if (r == 0 && strcmp(c->coletor_id, mqtt_coletor_id()) != 0) {
        ESP_LOGW(TAG, "config gravada e de %s, mas este coletor e %s; ignorada",
                 c->coletor_id, mqtt_coletor_id());
        memset(c, 0, sizeof *c);
        r = -1;
    }
    return r;
}

static void ao_config(const char *payload, int len) {
    if (len <= 0 || (size_t)len > CONFIG_JSON_MAX) {
        ESP_LOGW(TAG, "payload de config com %d bytes; recusado", len);
        return;
    }

    travar();
    int r = config_aplicar(&s_vigente, payload, (size_t)len, mqtt_coletor_id());
    unsigned versao = s_vigente.config_version;
    size_t n_canais = s_vigente.n_canais;
    char hub[48], col[48];
    strcpy(hub, s_vigente.hub_id);
    strcpy(col, s_vigente.coletor_id);
    destravar();

    if (r == CONFIG_ERRO_OUTRO_COLETOR) {
        /* ESP_LOGE e nao W: isto e cadastro errado no Odoo, e o coletor fica
         * parado na config anterior ate alguem o corrigir. */
        ESP_LOGE(TAG, "config no topico de %s destinada a outro coletor; "
                      "RECUSADA — corrigir o cadastro", mqtt_coletor_id());
        return;
    }
    if (r == -2) {
        ESP_LOGI(TAG, "config ignorada: nao e mais nova do que a v%u", versao);
        return;
    }
    if (r != 0) {
        ESP_LOGW(TAG, "config recusada; mantida a v%u", versao);
        return;
    }

    ESP_LOGI(TAG, "config v%u aplicada: %s/%s, %u canais", versao, hub, col,
             (unsigned)n_canais);
    config_salvar_nvs(&s_vigente, payload, (size_t)len);

    /*
     * `sd_livre` a zero DE PROPOSITO. O numero real vinha de um f_getfree, ou
     * seja uma leitura do cartao — de dentro do handler de eventos do MQTT, na
     * tarefa que tem de responder ao keepalive de 30 s, e sobre o mesmo SPI que
     * a tarefa de coleta usa sem trava nenhuma. O batimento da coleta publica o
     * valor verdadeiro no ciclo seguinte; o que interessa nesta publicacao e a
     * `config_version`, que e por onde o Odoo ve o drift.
     */
    /*
     * A heap vai com o valor VERDADEIRO, ao contrario do `sd_livre` acima: ler
     * um minimo de heap e uma leitura de contador que o alocador ja mantem, nao
     * toca no SPI e nao demora nada de mensuravel no handler de eventos. Zero
     * aqui nao era barato, era MENTIRA — num payload retido, "heap minima 0" e
     * exatamente o que um monitor le como placa a morrer, e ficaria de pe ate ao
     * batimento seguinte da coleta.
     */
    mqtt_publicar_status(versao, (unsigned long)(esp_timer_get_time() / 1000000), 0,
                         wifi_rssi(),
                         (unsigned long)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
                         (unsigned long)heap_caps_get_minimum_free_size(MALLOC_CAP_DMA));
}

void config_agente_iniciar(void) {
    if (!s_trava) s_trava = xSemaphoreCreateMutex();

    if (config_carregar_nvs(&s_vigente) == 0) {
        s_iniciada = 1;
        ESP_LOGI(TAG, "config v%u do NVS: %s/%s, %u canais", s_vigente.config_version,
                 s_vigente.hub_id, s_vigente.coletor_id, (unsigned)s_vigente.n_canais);
    } else {
        config_padrao_rdc15(&s_vigente);
        s_iniciada = 1;
        ESP_LOGW(TAG, "sem config gravada; fallback regulatorio RDC 15");
    }
    if (!config_identidade_completa(&s_vigente)) {
        ESP_LOGW(TAG, "sem identidade do cadastro: vigia e avisa, mas NAO sela "
                      "arquivo assinado");
    }
    mqtt_registrar_callback_config(ao_config);
}

#endif
