#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "mqtt_client.h"
#include "nvs.h"
#include "nvs_flash.h"

#include "rede/config_agente.h"
#include "rede/mqtt_cliente.h"
#include "rede/mqtt_payload.h"

static const char *TAG = "mqtt";

#define NVS_NAMESPACE "coletor"
#define NVS_CHAVE_BROKER "mqtt_host"
#define NVS_CHAVE_PORTA "mqtt_porta"
#define NVS_CHAVE_COLETOR "coletor_id"
#define NVS_CHAVE_HUB "hub_id"

static esp_mqtt_client_handle_t cliente;
static int ligado;
static char motivo[64];
static char s_coletor[48] = "COL-TEST-01";
static char s_hub[48] = "HUB-A";
static char topico_status[128];
static char topico_config[128];
static void (*cb_config)(const char *payload, int len);

static void ao_evento(void *arg, esp_event_base_t base, int32_t id, void *dados) {
    (void)arg;
    (void)base;
    esp_mqtt_event_handle_t ev = dados;

    switch ((esp_mqtt_event_id_t)id) {
        case MQTT_EVENT_CONNECTED:
            ligado = 1;
            motivo[0] = '\0';
            esp_mqtt_client_subscribe(cliente, topico_config, 1);
            ESP_LOGI(TAG, "ligado; a assinar %s", topico_config);
            break;
        case MQTT_EVENT_DISCONNECTED:
            ligado = 0;
            if (!motivo[0]) snprintf(motivo, sizeof motivo, "sem rede");
            ESP_LOGW(TAG, "desligado: %s", motivo);
            break;
        case MQTT_EVENT_DATA:
            if (!cb_config || ev->data_len <= 0) break;
            /*
             * Um payload maior do que o buffer de entrada chega PARTIDO: o
             * esp-mqtt volta ao post_data_event com o offset avancado e cada
             * pedaco vem como um MQTT_EVENT_DATA seu. Tratar cada pedaco como um
             * payload inteiro — que era o que isto fazia — da dois JSON
             * invalidos, duas recusas, e o coletor preso na config anterior PARA
             * SEMPRE sem nada partido a vista. O buffer de entrada foi aumentado
             * para CONFIG_JSON_MAX + 512, mas a guarda fica: e ela que
             * transforma "cala-se e fica na config velha" em algo que se ve.
             */
            if (ev->current_data_offset != 0 || ev->data_len != ev->total_data_len) {
                ESP_LOGE(TAG, "config partida em pedacos (%d de %d, offset %d): "
                              "DESCARTADA — aumentar buffer.size",
                         ev->data_len, ev->total_data_len, ev->current_data_offset);
                break;
            }
            /* O topico so vem no primeiro pedaco (nos seguintes e NULL). Hoje ha
             * uma so subscricao, mas este callback e de CONFIG e nao de "dados
             * quaisquer" — a segunda subscricao nao vai avisar ninguem. */
            if (!ev->topic || (size_t)ev->topic_len != strlen(topico_config) ||
                strncmp(ev->topic, topico_config, (size_t)ev->topic_len) != 0) {
                break;
            }
            cb_config(ev->data, ev->data_len);
            break;
        case MQTT_EVENT_ERROR:
            /* A distincao que o design §5.2 exige. Recusa de ligacao com um
             * codigo de retorno do broker e cadastro/credencial — mandar o
             * tecnico verificar cabos seria mandá-lo ao sitio errado. */
            if (ev->error_handle &&
                ev->error_handle->error_type == MQTT_ERROR_TYPE_CONNECTION_REFUSED) {
                snprintf(motivo, sizeof motivo, "auth recusada - cadastro no Odoo");
            } else {
                snprintf(motivo, sizeof motivo, "sem rede");
            }
            ESP_LOGW(TAG, "erro: %s", motivo);
            break;
        default:
            break;
    }
}

static void ler_texto(nvs_handle_t h, const char *chave, char *saida, size_t n) {
    size_t tam = n;
    char lido[64];
    if (nvs_get_str(h, chave, lido, &tam) == ESP_OK && lido[0]) {
        snprintf(saida, n, "%s", lido);
    }
}

/*
 * Os dois ids de bootstrap, lidos uma so vez. Separado do mqtt_iniciar porque o
 * config_agente_iniciar() corre ANTES dele (a config e retida e o callback tem
 * de estar registado a tempo) e ja precisa do coletor_id como referencia — sem
 * isto a comparacao com o id que vem na config seria feita contra o valor de
 * compilacao, "COL-TEST-01", numa placa que se chama outra coisa.
 */
static void carregar_identidade(void) {
    static int feito;
    if (feito) return;

    nvs_handle_t h;
    /*
     * O `feito` so se arma DEPOIS de o NVS abrir. Se ele ainda nao estiver
     * inicializado — ou se falhar por qualquer razao — a proxima chamada tenta
     * outra vez, em vez de carimbar para sempre o "COL-TEST-01" de compilacao.
     *
     * Isto nao e teorico. O que inicializa o NVS neste arranque e o
     * `assinador_iniciar()` do main.c, catorze linhas antes do
     * `config_agente_iniciar()`; NAO e o ui_iniciar(), apesar do que dizia o
     * comentario do config_agente.h. Com o `feito` armado a frente do open,
     * bastava reordenar o main.c para o coletor latchar o id errado, recusar a
     * propria config gravada (que nomeia o id verdadeiro), cair no fallback
     * RDC 15 — que nao tem identidade — e nao gravar arquivo NENHUM, com um
     * unico ESP_LOGW por sintoma.
     */
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &h) != ESP_OK) return;
    feito = 1;
    ler_texto(h, NVS_CHAVE_COLETOR, s_coletor, sizeof s_coletor);
    ler_texto(h, NVS_CHAVE_HUB, s_hub, sizeof s_hub);
    nvs_close(h);
}

const char *mqtt_coletor_id(void) {
    carregar_identidade();
    return s_coletor;
}

int mqtt_iniciar(void) {
    char host[64] = {0};
    unsigned porta = 1883;

    carregar_identidade();

    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &h) == ESP_OK) {
        size_t n = sizeof host;
        nvs_get_str(h, NVS_CHAVE_BROKER, host, &n);
        uint16_t p = 0;
        if (nvs_get_u16(h, NVS_CHAVE_PORTA, &p) == ESP_OK && p) porta = p;
        nvs_close(h);
    }

    if (!host[0]) {
        ESP_LOGW(TAG, "sem broker no NVS; configurar no painel");
        snprintf(motivo, sizeof motivo, "broker por configurar");
        return -1;
    }

    char uri[96];
    snprintf(uri, sizeof uri, "mqtt://%s:%u", host, porta);
    snprintf(topico_status, sizeof topico_status, "sentinela/status/coletor/%s", s_coletor);
    snprintf(topico_config, sizeof topico_config, "sentinela/config/coletor/%s", s_coletor);

    esp_mqtt_client_config_t cfg = {
        .broker.address.uri = uri,
        /*
         * Keepalive de 30 s em vez dos 120 s de omissao. E ele que decide quanto
         * tempo um coletor morto continua a aparecer como vivo: o broker so
         * publica o LWT quando o keepalive expira, e uma placa que perde energia
         * nao envia FIN nenhum. Num sistema que existe para provar monitorizacao
         * continua, dois minutos de mentira sao muitos; o custo e um PINGREQ de
         * 2 bytes de meio em meio minuto.
         */
        .session.keepalive = 30,
        /*
         * O buffer de ENTRADA de omissao sao 1024 bytes e a config nao cabe la:
         * depois do topico e dos cabecalhos o primeiro pedaco leva ~980 bytes de
         * payload, portanto quatro canais (~1,5 kB) ja chegam partidos e
         * dezasseis (5,6 kB) chegam em seis. Sem isto o CONFIG_JSON_MAX de 8 kB
         * era inalcancavel e o tecto real eram dois canais — e uma config de
         * bancada de 1-2 canais cabe num pedaco e funciona lindamente, que e
         * exactamente porque isto passaria daqui ate ao cliente.
         *
         * `out_size` explicito porque assume o valor de `size` quando fica a
         * zero: sem esta linha o buffer de SAIDA subia tambem para 8,7 kB, e
         * ninguem publica payloads desse tamanho.
         */
        .buffer.size = CONFIG_JSON_MAX + 512,
        .buffer.out_size = 1024,
        /*
         * O LWT tem de estar configurado ANTES de ligar — e o broker que o
         * publica quando nos calamos sem nos despedir, e um coletor que morre
         * sem isto fica "online" na SPA para sempre. Retido pela mesma razao:
         * quem chegar depois tem de ver o ultimo estado conhecido.
         */
        .session.last_will = {
            .topic = topico_status,
            .msg = MQTT_PAYLOAD_LWT,
            .msg_len = (int)strlen(MQTT_PAYLOAD_LWT),
            .qos = 1,
            .retain = 1,
        },
    };

    cliente = esp_mqtt_client_init(&cfg);
    if (!cliente) return -1;
    esp_mqtt_client_register_event(cliente, ESP_EVENT_ANY_ID, ao_evento, NULL);
    if (esp_mqtt_client_start(cliente) != ESP_OK) return -1;

    ESP_LOGI(TAG, "a ligar a %s como %s/%s", uri, s_hub, s_coletor);
    return 0;
}

int mqtt_ligado(void) { return ligado; }

const char *mqtt_motivo_falha(void) { return motivo; }

void mqtt_registrar_callback_config(void (*cb)(const char *payload, int len)) {
    cb_config = cb;
}

/* QoS 0 para telemetria e alarme: a prova esta no cartao, e uma retransmissao
 * atrasada aqui so atrasaria a proxima leitura. */
static int publicar(const char *topico, const char *payload, int qos, int retido) {
    if (!cliente || !ligado) return -1;
    int id = esp_mqtt_client_publish(cliente, topico, payload, 0, qos, retido);
    return id < 0 ? -1 : 0;
}

int mqtt_publicar_telemetria(const char *sensor_id, const char *timestamp,
                             const char *tipo_medida, double valor,
                             const char *unidade, const char *area_id,
                             const char *status) {
    char payload[512], topico[160];
    if (mqtt_montar_telemetria(payload, sizeof payload, timestamp, tipo_medida, valor,
                               unidade, area_id, status) != 0) return -1;
    snprintf(topico, sizeof topico, "sentinela/telemetria/%s/%s/%s", s_hub, s_coletor,
             sensor_id);
    return publicar(topico, payload, 0, 0);
}

int mqtt_publicar_alarme(const char *sensor_id, const char *timestamp,
                         const char *area_id, const char *tipo_medida,
                         const char *tipo_evento, const char *tipo_violacao,
                         double valor, int tem_min, double lmin,
                         int tem_max, double lmax) {
    char payload[512], topico[160];
    if (mqtt_montar_alarme(payload, sizeof payload, sensor_id, timestamp, area_id,
                           tipo_medida, tipo_evento, tipo_violacao, valor,
                           tem_min, lmin, tem_max, lmax) != 0) return -1;
    snprintf(topico, sizeof topico, "sentinela/alarme/%s/%s/%s", s_hub, s_coletor,
             sensor_id);
    /* Alarme vai em QoS 1: e um evento, nao uma amostra que se repete a seguir. */
    return publicar(topico, payload, 1, 0);
}

int mqtt_publicar_status(unsigned config_version_aplicada, unsigned long uptime_s,
                         unsigned long sd_livre_kb, int rssi,
                         unsigned long heap_int_min_b, unsigned long heap_dma_min_b) {
    char payload[256];
    if (mqtt_montar_status(payload, sizeof payload, config_version_aplicada, uptime_s,
                           sd_livre_kb, rssi, heap_int_min_b, heap_dma_min_b) != 0) return -1;
    return publicar(topico_status, payload, 1, 1);
}
