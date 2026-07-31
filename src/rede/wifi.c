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

/*
 * O motivo da desconexao e a diferenca entre "senha errada" e "o AP mandou-nos
 * embora", e sem ele so resta adivinhar. Os que aparecem de facto em campo:
 *   15  / 204  handshake a expirar — quase sempre senha errada
 *   201        AP nao encontrado (SSID mal escrito, ou fora de alcance)
 *   2 / 3 / 4  o AP desassociou (sinal fraco, AP cheio, roaming)
 *   205        ligacao perdida
 */
static const char *motivo_texto(uint8_t r) {
    switch (r) {
        case 15: case 204: return "handshake expirou (senha errada?)";
        case 201: return "AP nao encontrado (SSID errado ou fora de alcance)";
        case 205: return "ligacao perdida";
        case 2: case 3: case 4: return "o AP desassociou-nos";
        default: return "ver esp_wifi_types.h";
    }
}

static void ao_evento(void *arg, esp_event_base_t base, int32_t id, void *dados) {
    (void)arg;
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        const wifi_event_sta_disconnected_t *d = dados;
        uint8_t motivo = d ? d->reason : 0;
        ligado = 0;
        quedas++;
        /* Sem limite de ritmo isto enche a consola a cada 6 s, mas e o que se
         * quer enquanto nao ligar: e o unico sinal de porque nao liga. */
        ESP_LOGW(TAG, "desligado (%u): motivo %u — %s", quedas, motivo,
                 motivo_texto(motivo));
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
     * nao garante ordem entre os dois — repetir e barato e devolve ESP_OK.
     *
     * NAO apagar o NVS no ramo de erro: desde a T7 este namespace guarda a
     * chave privada EC ("ec_priv"), que nao se recupera. Trocar um SSID por uma
     * identidade e um mau negocio — e chegar aqui ja implica ter lido as
     * credenciais com sucesso, portanto o NVS esta de pe. */
    esp_err_t e = nvs_flash_init();
    if (e != ESP_OK) ESP_LOGW(TAG, "nvs_flash_init: %s", esp_err_to_name(e));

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
    /*
     * Poupanca de energia DESLIGADA. O projecto irmao (esp32-Fitadigital,
     * `net_services.cpp:104-105`) faz o mesmo nesta mesma placa, e chegou la
     * pela mesma estrada: com `pm start, type: 1` o modem dorme entre DTIMs e
     * uma transferencia TCP grande fica a meio sem erro nenhum — o `send`
     * aceita, o cliente nao recebe, e nao ha FIN nem RST para explicar.
     *
     * ATENCAO ao que isto NAO e: na bancada de 2026-07-31 desligar a poupanca
     * NAO curou as transferencias, porque a causa era outra (heap interna
     * esgotada — ver o batimento da coleta e o TODO). Fica porque e a decisao
     * certa para um coletor ligado a corrente e porque tira uma variavel do
     * caminho, nao porque tenha resolvido alguma coisa.
     */
    (void)esp_wifi_set_ps(WIFI_PS_NONE);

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
