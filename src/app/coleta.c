/*
 * Costura entre o barramento e o ecra: le o dispositivo, passa cada canal pelo
 * detector de alarme e empurra para a UI. E o sitio onde o mock deixou de ser
 * preciso — as telas nao dao pela diferenca porque a interface e a mesma.
 */
#include <stdio.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "esp_log.h"
#include "esp_timer.h"

#include "alarme/detector.h"
#include "app/coleta.h"
#include "medicao/leitor.h"
#include "ui/ui.h"

static const char *TAG = "coleta";

#define UART_MODBUS   1     /* UART0 tem os pinos tomados pelo 485 (HARDWARE.md §7) */
#define PINO_TX      44
#define PINO_RX      43
#define BAUD       9600
#define ENDERECO      1
#define PERIODO_MS 1000
#define HISTERESE_N   3
#define MARGEM_SAIDA  0.0

/*
 * ponytail: tabela fixa ate a T11 (agente de config) existir. E ficção
 * plausivel — 4-20 mA de um transdutor de temperatura — e nao vem do Odoo, por
 * isso NAO serve para gravar ficheiro assinado: os sensor_id tem de casar com o
 * cadastro, senao a ingestao rejeita. Serve para o barramento e o vidro.
 * Substituir pela config descarregada, nao acrescentar mais linhas aqui.
 */
#define N_CANAIS 12

static canal_cfg_t s_canais[N_CANAIS];
static estado_sensor_t s_estado[N_CANAIS];
static int64_t s_alarme_desde[N_CANAIS];

static const struct {
    const char *id, *area;
    double lmin, lmax;
} PADRAO[N_CANAIS] = {
    {"CAM-01", "Camara Fria 1", -20.0, -15.0},
    {"CAM-02", "Camara Fria 1", -20.0, -15.0},
    {"CAM-03", "Camara Fria 2", -20.0, -15.0},
    {"CAM-04", "Camara Fria 2", -20.0, -15.0},
    {"CAM-05", "Camara Fria 3", -20.0, -15.0},
    {"CAM-06", "Camara Fria 3", -20.0, -15.0},
    {"AMB-01", "Sala Tecnica",   15.0,  25.0},
    {"AMB-02", "Sala Tecnica",   15.0,  25.0},
    {"AMB-03", "Deposito",       15.0,  25.0},
    {"AMB-04", "Deposito",       15.0,  25.0},
    {"EST-01", "Estufa",         15.0,  30.0},
    {"EST-02", "Estufa",         15.0,  30.0},
};

static void montar_canais(void) {
    for (int i = 0; i < N_CANAIS; i++) {
        canal_cfg_t *c = &s_canais[i];
        memset(c, 0, sizeof *c);
        snprintf(c->sensor_id, sizeof c->sensor_id, "%s", PADRAO[i].id);
        snprintf(c->area_id, sizeof c->area_id, "%s", PADRAO[i].area);
        snprintf(c->tipo_medida, sizeof c->tipo_medida, "temperatura");
        snprintf(c->unidade, sizeof c->unidade, "C");
        snprintf(c->protocolo_origem, sizeof c->protocolo_origem, "modbus_rtu");
        c->canal = (uint8_t)(i + 1);
        c->tem_map = 1;
        c->map_in[0] = 4.0;   c->map_in[1] = 20.0;
        c->map_out[0] = -50.0; c->map_out[1] = 150.0;
        /* Faixa fisica um pouco mais larga que o map: valor fora dela e o
         * transdutor a falhar (lacado a 0 mA, fio partido), nao alarme. */
        c->tem_faixa_min = 1; c->faixa_min = -55.0;
        c->tem_faixa_max = 1; c->faixa_max = 155.0;
        c->alpha = 0.3;
        c->cert_ver = 0;
        c->cal_ganho = 1.0; c->cal_offset = 0.0;
        c->tem_min = 1; c->limite_min = PADRAO[i].lmin;
        c->tem_max = 1; c->limite_max = PADRAO[i].lmax;

        snprintf(s_estado[i].sensor_id, sizeof s_estado[i].sensor_id, "%s", PADRAO[i].id);
    }
}

static void tarefa_coleta(void *arg) {
    (void)arg;
    montar_canais();

    for (int i = 0; i < N_CANAIS; i++) {
        ui_registrar_sensor(s_canais[i].sensor_id, s_canais[i].area_id,
                            s_canais[i].unidade,
                            s_canais[i].tem_min, s_canais[i].limite_min,
                            s_canais[i].tem_max, s_canais[i].limite_max);
    }

    if (leitor_iniciar(UART_MODBUS, PINO_TX, PINO_RX, -1, BAUD, 'N', 1) != 0) {
        ESP_LOGE(TAG, "UART do Modbus nao arrancou; a tarefa termina");
        vTaskDelete(NULL);
        return;
    }

    leitura_t leituras[N_CANAIS];
    while (1) {
        leitor_ler_dispositivo(ENDERECO, s_canais, N_CANAIS, leituras);

        for (int i = 0; i < N_CANAIS; i++) {
            int ok = strcmp(leituras[i].status, "ok") == 0;
            evento_alarme_t ev = detector_avaliar(&s_estado[i], ok, leituras[i].valor,
                                                  s_canais[i].tem_min, s_canais[i].limite_min,
                                                  s_canais[i].tem_max, s_canais[i].limite_max,
                                                  HISTERESE_N, MARGEM_SAIDA);
            if (ev.houve_evento && ev.tipo_evento == 1) s_alarme_desde[i] = esp_timer_get_time();

            ui_atualizar_leitura(s_canais[i].sensor_id, leituras[i].valor,
                                 s_canais[i].unidade, leituras[i].status,
                                 s_estado[i].em_alarme,
                                 s_canais[i].tem_min, s_canais[i].limite_min,
                                 s_canais[i].tem_max, s_canais[i].limite_max);

            if (s_estado[i].em_alarme) {
                unsigned long seg =
                    (unsigned long)((esp_timer_get_time() - s_alarme_desde[i]) / 1000000);
                /* A direccao vem do detector, nunca dos limites: e ele que viu a
                 * sequencia. Deduzi-la aqui era a divergencia entre o tile e o
                 * cartao de alarme que a UI ja tinha. */
                ui_alarme_mostrar(s_canais[i].sensor_id, leituras[i].valor,
                                  s_estado[i].tipo_violacao == 1 ? "acima" : "abaixo", seg);
            } else {
                ui_alarme_esconder(s_canais[i].sensor_id);
            }
        }

        int respondendo; unsigned erros, latencia;
        leitor_estatistica(ENDERECO, &respondendo, &erros, &latencia);
        ui_diag_atualizar(ENDERECO, respondendo, erros, latencia);

        /* WiFi/MQTT/hora/SD ainda nao tem fonte (T8, T10, T15). Mostrar zero e
         * o estado verdadeiro: nao ha rede configurada nem relogio sincronizado. */
        ui_atualizar_status(0, 0, 0, "--:--:--");

        vTaskDelay(pdMS_TO_TICKS(PERIODO_MS));
    }
}

void coleta_iniciar(void) {
    xTaskCreate(tarefa_coleta, "coleta", 4096, NULL, 3, NULL);
}
