#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "esp_log.h"
#include "esp_netif_sntp.h"

#include "rede/relogio.h"

static const char *TAG = "relogio";

/*
 * Fuso fixo -03:00, sem horario de verao. O Brasil aboliu o horario de verao em
 * 2019, e o contrato quer o offset escrito na linha — uma regra de DST fazia o
 * offset mudar a meio do ano e partiria a comparacao com o cadastro. Se um dia
 * for preciso outro fuso, vem da config (T11), nao daqui.
 */
#define TZ_COLETOR "<-03>3"

/* 2025-01-01T00:00:00Z. Qualquer coisa antes disto e o relogio por acertar: o
 * ESP32 arranca em 1970 e um firmware novo nunca corre num passado real. */
#define LIMIAR_SANIDADE 1735689600

static int sincronizado;

void relogio_iniciar(void) {
    setenv("TZ", TZ_COLETOR, 1);
    tzset();

    /*
     * Um servidor fixo e mais nada. A primeira versao pedia tambem o servidor
     * anunciado por DHCP, e isso exige CONFIG_LWIP_DHCP_GET_NTP_SRV — sem ele o
     * esp_netif_sntp_init recusa com ESP_ERR_INVALID_ARG e o relogio nunca
     * arranca. Um knob a mais do que o preciso custou uma gravacao.
     *
     * ponytail: numa fabrica sem saida para a internet isto nao acerta, e a hora
     * teria de vir do Hub. Fica para quando a config (T11) disser qual e a fonte
     * — inventar agora um segundo caminho que ninguem exercita e adivinhar.
     */
    esp_sntp_config_t cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
    cfg.start = true;
    cfg.renew_servers_after_new_IP = true;
    cfg.ip_event_to_renew = IP_EVENT_STA_GOT_IP;

    esp_err_t e = esp_netif_sntp_init(&cfg);
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "esp_netif_sntp_init: %s", esp_err_to_name(e));
        return;
    }
    ESP_LOGI(TAG, "SNTP a correr; fuso %s", TZ_COLETOR);
}

int relogio_valido(void) {
    if (sincronizado) return 1;
    if (time(NULL) >= LIMIAR_SANIDADE) {
        sincronizado = 1;
        char agora[32];
        relogio_iso8601(agora, sizeof agora);
        ESP_LOGI(TAG, "hora sincronizada: %s", agora);
        return 1;
    }
    return 0;
}

int relogio_iso8601(char *saida, size_t n) {
    if (time(NULL) < LIMIAR_SANIDADE) return -1;
    time_t agora = time(NULL);
    struct tm local;
    localtime_r(&agora, &local);
    /* %z da "-0300"; o contrato quer "-03:00", por isso a hora e o offset sao
     * montados a mao em vez de sairem de um so strftime. */
    char base[24], off[8];
    strftime(base, sizeof base, "%Y-%m-%dT%H:%M:%S", &local);
    strftime(off, sizeof off, "%z", &local);
    if (strlen(off) == 5) {
        snprintf(saida, n, "%s%c%c%c:%c%c", base, off[0], off[1], off[2], off[3], off[4]);
    } else {
        snprintf(saida, n, "%s%s", base, off);
    }
    return 0;
}

void relogio_hora_curta(char *saida, size_t n) {
    if (!relogio_valido()) {
        snprintf(saida, n, "--:--:--");
        return;
    }
    time_t agora = time(NULL);
    struct tm local;
    localtime_r(&agora, &local);
    strftime(saida, n, "%H:%M:%S", &local);
}

void relogio_dia_curto(char *saida, size_t n) {
    if (!relogio_valido()) {
        snprintf(saida, n, "--/--");
        return;
    }
    time_t agora = time(NULL);
    struct tm local;
    localtime_r(&agora, &local);
    strftime(saida, n, "%d/%m", &local);
}

int relogio_data(char *saida, size_t n) {
    if (!relogio_valido()) return -1;
    time_t agora = time(NULL);
    struct tm local;
    localtime_r(&agora, &local);
    strftime(saida, n, "%Y-%m-%d", &local);
    return 0;
}

const char *relogio_fonte(void) { return relogio_valido() ? "NTP" : "sem hora"; }
