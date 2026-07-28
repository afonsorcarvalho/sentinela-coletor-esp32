/*
 * Gerador de leituras falsas — anda atras da MESMA interface que o leitor
 * real da Task 9 vai usar. Quando ele chegar, troca-se a fonte e as telas nao
 * dao pela diferenca. Mock que se deita fora e desperdicio; mock atras da
 * interface certa e a interface a ser escrita mais cedo.
 */
#include <math.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "ui.h"

typedef struct {
    const char *id, *area, *unidade;
    double base, amplitude, lmin, lmax;
} mock_sensor_t;

static const mock_sensor_t SENSORES[] = {
    {"CAM-01", "Camara Fria 1", "C", -18.0, 1.5, -20.0, -15.0},
    {"CAM-02", "Camara Fria 1", "C", -18.5, 1.5, -20.0, -15.0},
    {"CAM-03", "Camara Fria 2", "C", -19.0, 1.2, -20.0, -15.0},
    {"CAM-04", "Camara Fria 2", "C", -17.5, 1.8, -20.0, -15.0},
    {"CAM-05", "Camara Fria 3", "C", -18.2, 1.4, -20.0, -15.0},
    /* Id longo de proposito, e o unico: o campo aceita 48 caracteres e o §11 do
     * spec avisa que a densidade 12 (tile de 146 px) e onde ele parte. Com todos
     * os ids a seis caracteres, o truncamento nunca era exercitado e o defeito so
     * aparecia em campo, com o nome que o cliente escolhesse. Este sobe de alarme
     * como os outros, portanto passa pelo pior caso — id longo AO LADO do estado. */
    {"CAM-EXPEDICAO-06", "Camara Fria 3", "C", -16.8, 2.0, -20.0, -15.0},
    {"AMB-01", "Sala Tecnica",  "C",  22.0, 2.0,  15.0,  25.0},
    {"AMB-02", "Sala Tecnica",  "C",  21.5, 2.0,  15.0,  25.0},
    {"AMB-03", "Deposito",      "C",  23.0, 2.5,  15.0,  25.0},
    {"AMB-04", "Deposito",      "C",  21.0, 2.0,  15.0,  25.0},
    {"EST-01", "Estufa",     "bar",   4.2, 1.0,   2.0,   8.0},
    {"EST-02", "Estufa",     "bar",   5.1, 1.5,   2.0,   8.0},
};
#define N_MOCK (sizeof SENSORES / sizeof SENSORES[0])

static void tarefa_mock(void *arg) {
    (void)arg;
    for (size_t i = 0; i < N_MOCK; i++) {
        ui_registrar_sensor(SENSORES[i].id, SENSORES[i].area, SENSORES[i].unidade,
                            1, SENSORES[i].lmin, 1, SENSORES[i].lmax);
    }

    unsigned t = 0;
    while (1) {
        for (size_t i = 0; i < N_MOCK; i++) {
            const mock_sensor_t *m = &SENSORES[i];
            /* Fase por sensor para os valores nao subirem todos juntos. */
            double v = m->base + m->amplitude * sin((t + i * 7) * 0.15);
            int alarme = (m->lmin > v) || (v > m->lmax);

            /* O CAM-01 cai de 45 em 45 s e fica mudo 20 s. Sem isto o mock so
             * produzia "ok" e o caminho de offline nunca era exercitado: o tile
             * cinzento a guardar o ultimo valor, o "Dispositivo: sensor_offline"
             * no detalhe, e sobretudo a idade da leitura a CRESCER em vez de
             * reiniciar a cada tentativa falhada. A captura t11-offline-detalhe
             * so existiu porque alguem editou isto a mao. */
            int mudo = (i == 0) && ((t % 45) >= 25);
            ui_atualizar_leitura(m->id, v, m->unidade,
                                 mudo ? "sensor_offline" : "ok",
                                 mudo ? 0 : alarme,
                                 1, m->lmin, 1, m->lmax);
            if (mudo) {
                ui_alarme_esconder(m->id);
            } else if (alarme) {
                ui_alarme_mostrar(m->id, v, v > m->lmax ? "acima" : "abaixo", 0);
            } else {
                ui_alarme_esconder(m->id);
            }
        }
        ui_atualizar_status(1, 1, 7 * 1024 * 1024, "28/07", "14:32:07");

        /* Barramento: enderecos vivos com latencia a variar entre 10 e 30 ms, e
         * dois mudos a acumular CRC — o caso que a tela existe para mostrar.
         *
         * Sao oito de proposito, e nao os tres do inicio: a tabela so mostra
         * quatro linhas, portanto tres nunca a enchiam e o transbordo ficava por
         * exercitar. Quem quisesse ver a contagem no titulo e a sombra do rodape
         * tinha de editar isto a mao — e foi o que aconteceu na captura da T11.
         * Um mock que nunca chega ao caso dificil nao prova nada sobre ele. */
        ui_diag_atualizar(1, 1, 0, 10 + t % 21);
        ui_diag_atualizar(2, 1, 3, 14 + t % 17);
        ui_diag_atualizar(3, 0, 40 + t / 3, 0);
        ui_diag_atualizar(4, 1, 0, 16 + t % 13);
        ui_diag_atualizar(5, 1, 1, 21 + t % 11);
        ui_diag_atualizar(6, 0, 7, 0);
        ui_diag_atualizar(7, 1, 0, 24 + t % 9);
        ui_diag_atualizar(8, 1, 12, 26 + t % 7);

        /* Cicla os tres estados do MQTT de 10 em 10 s. "sem rede" e "auth
         * recusada" tem de ser distinguiveis na tela (design §5.2), e um mock que
         * so mostrasse o caso feliz nunca provava isso. */
        int mqtt_ok = 1;
        const char *motivo = "";
        switch ((t / 10) % 3) {
            case 1: mqtt_ok = 0; motivo = "sem rede"; break;
            case 2: mqtt_ok = 0; motivo = "auth recusada - cadastro no Odoo"; break;
            default: break;
        }
        ui_diag_atualizar_rede("REDE-TESTE", -62, mqtt_ok, motivo,
                               7 * 1024 * 1024,
                               "2026-07-27_HUB-A-COL-A_leituras.txt", 12, "NTP");
        t++;
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}

void ui_mock_iniciar(void) {
    xTaskCreate(tarefa_mock, "mock", 4096, NULL, 3, NULL);
}
