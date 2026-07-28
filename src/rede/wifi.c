#include <string.h>

#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "nvs.h"
#include "nvs_flash.h"

#include "rede/wifi.h"

static const char *TAG = "wifi";

#define NVS_NAMESPACE "coletor"
#define NVS_CHAVE_SSID "wifi_ssid"
#define NVS_CHAVE_SENHA "wifi_senha"

/* A reconexao e infinita de proposito: o coletor fica em camaras frias e
 * corredores tecnicos, onde o AP cai e volta. Desistir ao fim de N tentativas
 * daria um aparelho que precisa de alguem para o reiniciar — e ninguem passa
 * por la. O que se conta e o numero de quedas, para o diagnostico as mostrar. */
static int ligado;
static char ssid_actual[33];
static unsigned quedas;

static void ao_evento(void *arg, esp_event_base_t base, int32_t id, void *dados) {
    (void)arg;
    (void)dados;
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        if (ligado) {
            ligado = 0;
            quedas++;
            ESP_LOGW(TAG, "ligacao caiu (%u vezes); a tentar de novo", quedas);
        }
        esp_wifi_connect();
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ligado = 1;
        ESP_LOGI(TAG, "ligado a \"%s\"", ssid_actual);
    }
}

static int credenciais_do_nvs(char *ssid, size_t ssid_n, char *senha, size_t senha_n) {
    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &h) != ESP_OK) return -1;

    size_t n = ssid_n;
    esp_err_t e = nvs_get_str(h, NVS_CHAVE_SSID, ssid, &n);
    if (e == ESP_OK) {
        n = senha_n;
        /* Rede aberta e um caso legitimo: senha ausente nao e erro. */
        if (nvs_get_str(h, NVS_CHAVE_SENHA, senha, &n) != ESP_OK) senha[0] = '\0';
    }
    nvs_close(h);
    return (e == ESP_OK && ssid[0]) ? 0 : -1;
}

int wifi_iniciar(void) {
    char ssid[33] = {0}, senha[65] = {0};
    if (credenciais_do_nvs(ssid, sizeof ssid, senha, sizeof senha) != 0) {
        ESP_LOGW(TAG, "sem SSID no NVS; configurar no painel (gaveta > Configuracao)");
        return -1;
    }
    snprintf(ssid_actual, sizeof ssid_actual, "%s", ssid);

    /* O nvs_flash_init ja foi feito pela tela de configuracao, mas o arranque
     * nao garante ordem entre os dois — repetir e barato e devolve ESP_OK. */
    esp_err_t e = nvs_flash_init();
    if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase();
        nvs_flash_init();
    }

    if (esp_netif_init() != ESP_OK) return -2;
    if (esp_event_loop_create_default() != ESP_OK) { /* ja existe: seguir */ }
    esp_netif_create_default_wifi_sta();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    if (esp_wifi_init(&cfg) != ESP_OK) return -2;

    esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, ao_evento, NULL, NULL);
    esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, ao_evento, NULL, NULL);

    wifi_config_t wcfg = {0};
    snprintf((char *)wcfg.sta.ssid, sizeof wcfg.sta.ssid, "%s", ssid);
    snprintf((char *)wcfg.sta.password, sizeof wcfg.sta.password, "%s", senha);

    if (esp_wifi_set_mode(WIFI_MODE_STA) != ESP_OK) return -2;
    if (esp_wifi_set_config(WIFI_IF_STA, &wcfg) != ESP_OK) return -2;
    if (esp_wifi_start() != ESP_OK) return -2;

    ESP_LOGI(TAG, "a tentar \"%s\"", ssid);
    return 0;
}

int wifi_ligado(void) { return ligado; }

const char *wifi_ssid(void) { return ssid_actual; }

int wifi_rssi(void) {
    wifi_ap_record_t ap;
    if (!ligado || esp_wifi_sta_get_ap_info(&ap) != ESP_OK) return 0;
    return ap.rssi;
}
