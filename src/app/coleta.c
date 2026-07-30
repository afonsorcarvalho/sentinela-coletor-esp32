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
#include "armazenamento/sd.h"
#include "aviso/padrao.h"
#include "rede/config_agente.h"
#include "rede/mqtt_cliente.h"
#include "rede/relogio.h"
#include "rede/wifi.h"
#include "medicao/leitor.h"
#include "ui/ui.h"

static const char *TAG = "coleta";

#define UART_MODBUS   1     /* UART0 tem os pinos tomados pelo 485 (HARDWARE.md §7) */
#define PINO_TX      44
#define PINO_RX      43
#define BAUD       9600
#define ENDERECO      1
#define PERIODO_MS 1000
/* 5 s: quem acaba de meter o cartao fica a olhar para o ecra, e 30 s le-se como
 * avariado. Menos do que isto paga latencia de I2C sem necessidade — o CS do
 * cartao vive no expansor.
 *
 * TEMPO e nao ciclos, e isto foi medido: este ciclo NAO corre a 1 Hz. Com o
 * RS-485 sem dispositivo cada leitura espera o timeout, e uma volta chega a
 * levar varios segundos — contar "5 ciclos" dava perto de 30 s, exactamente o
 * valor que o spec diz que se le como avariado. Contar ciclos so funciona se o
 * ciclo tiver duracao fixa, e este nao tem. */
#define SD_VERIFICA_US (5 * 1000 * 1000)
#define HISTERESE_N   3
#define MARGEM_SAIDA  0.0
/* Andaime de bring-up: custa ~43 s de arranque, por isso fica desligado. Mantido
 * no codigo porque foi o que separou "modulo mudo" de "modulo noutro endereco",
 * e a proxima instalacao vai precisar da mesma resposta. */
#define VARRER_ENDERECOS_NO_ARRANQUE 0

/*
 * ponytail: tabela fixa ate a T11 (agente de config) existir. Descreve a
 * bancada real — um N4AIB16 no endereco 1 com dois transdutores.
 *
 * Os sensor_id e a area vem agora do cadastro do Odoo (coletor id 884,
 * COL-ESP32-01, area "Bancada RS-485", site Hospital Demonstracao), portanto ja
 * casam com a ingestao. O que continua inventado sao os LIMIARES DE ALARME
 * (10..40 C e -25..25 Pa): esses descem pela config, e ate ela chegar um alarme
 * daqui nao significa nada em termos regulatorios.
 *
 * `tipo_medida` do canal 2 esta como "pressao_diferencial", que e como o cadastro
 * lhe chama. Se a ingestao esperar outro token, e uma linha.
 *
 * Substituir pela config descarregada, nao acrescentar mais linhas aqui.
 *
 * ATENCAO ao 0-20 mA: ao contrario do 4-20, nao tem zero vivo. Fio partido le
 * 0 mA, que aqui e 0 C / -50 Pa — valores DENTRO da faixa. A malha nao consegue
 * distinguir sensor morto de leitura no fundo da escala, e nenhum gate de
 * plausibilidade o resolve. So o silencio do proprio N4AIB16 e detectavel.
 */
#define N_CANAIS 2

static canal_cfg_t s_canais[N_CANAIS];
static estado_sensor_t s_estado[N_CANAIS];
static int64_t s_alarme_desde[N_CANAIS];

static const struct {
    const char *id, *area, *tipo_medida, *unidade;
    uint8_t canal;
    double ma_min, ma_max;       /* faixa de corrente do transdutor */
    double eng_min, eng_max;     /* grandeza correspondente */
    double fisica_min, fisica_max; /* fora disto -> "suspeito" */
    double lmin, lmax;           /* limiar de alarme */
} PADRAO[N_CANAIS] = {
    {"SNR-ESP32-01", "Bancada RS-485", "temperatura", "C",  1,
     0.0, 20.0,   0.0, 100.0,   -1.0, 101.0,   10.0,  40.0},
    {"SNR-ESP32-02", "Bancada RS-485", "pressao_diferencial", "Pa", 2,
     0.0, 20.0, -50.0,  50.0,  -51.0,  51.0,  -25.0,  25.0},
};

static void montar_canais(void) {
    for (int i = 0; i < N_CANAIS; i++) {
        canal_cfg_t *c = &s_canais[i];
        memset(c, 0, sizeof *c);
        snprintf(c->sensor_id, sizeof c->sensor_id, "%s", PADRAO[i].id);
        snprintf(c->area_id, sizeof c->area_id, "%s", PADRAO[i].area);
        snprintf(c->tipo_medida, sizeof c->tipo_medida, "%s", PADRAO[i].tipo_medida);
        snprintf(c->unidade, sizeof c->unidade, "%s", PADRAO[i].unidade);
        snprintf(c->protocolo_origem, sizeof c->protocolo_origem, "modbus_rtu");
        c->canal = PADRAO[i].canal;
        c->tem_map = 1;
        c->map_in[0] = PADRAO[i].ma_min;   c->map_in[1] = PADRAO[i].ma_max;
        c->map_out[0] = PADRAO[i].eng_min; c->map_out[1] = PADRAO[i].eng_max;
        c->tem_faixa_min = 1; c->faixa_min = PADRAO[i].fisica_min;
        c->tem_faixa_max = 1; c->faixa_max = PADRAO[i].fisica_max;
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

#if VARRER_ENDERECOS_NO_ARRANQUE
    /* TEMPORARIO (bring-up). Perguntar so ao endereco configurado nao distingue
     * "modulo noutro endereco" de "modulo mudo". Uma passagem por 1..8 custa
     * ~12 s de arranque e responde a pergunta de uma vez. Apagar quando o
     * barramento estiver a dar leituras. */
    leitura_t descartar[N_CANAIS];
    /* Duas passagens: a atribuicao de pinos da wiki e a contraria. A wiki diz
     * RXD=43/TXD=44, mas transmitimos bem e nao recebemos nada, e a unica
     * maneira de excluir uma troca na documentacao e experimentar. */
    const struct { int tx, rx; } PINOS[] = {{PINO_TX, PINO_RX}, {PINO_RX, PINO_TX}};
    for (int p = 0; p < 2; p++) {
        ESP_LOGW(TAG, "varredura: tx=%d rx=%d a %d baud", PINOS[p].tx, PINOS[p].rx, BAUD);
        if (leitor_iniciar(UART_MODBUS, PINOS[p].tx, PINOS[p].rx, -1, BAUD, 'N', 1) != 0) {
            ESP_LOGE(TAG, "  reconfiguracao falhou");
            continue;
        }
        for (uint8_t a = 1; a <= 8; a++) {
            int r = leitor_ler_dispositivo(a, s_canais, N_CANAIS, descartar);
            ESP_LOGW(TAG, "  tx=%d rx=%d endereco %u: %s",
                     PINOS[p].tx, PINOS[p].rx, a, r == 0 ? "RESPONDE" : "sem resposta");
        }

        /* Sonda com FC03 no endereco 1. O manual do N4AIB16 diz que esta funcao
         * devolve excepcao 0x02 neste modulo — logo QUALQUER byte de volta aqui
         * prova que o caminho completo funciona, e o silencio ate com um pedido
         * que ele deveria recusar diz que ele nunca nos ouve. */
        uint8_t cru[16];
        int nb = leitor_sondar(1, 0x03, 0x0000, 0x0010, cru, sizeof cru, 1500);
        if (nb > 0) {
            ESP_LOGW(TAG, "  FC03 devolveu %d bytes: %02x %02x %02x %02x %02x",
                     nb, cru[0], nb > 1 ? cru[1] : 0, nb > 2 ? cru[2] : 0,
                     nb > 3 ? cru[3] : 0, nb > 4 ? cru[4] : 0);
        } else {
            ESP_LOGW(TAG, "  FC03 tambem mudo (%d)", nb);
        }
    }
    /* Voltar a atribuicao da wiki para o ciclo normal. */
    leitor_iniciar(UART_MODBUS, PINO_TX, PINO_RX, -1, BAUD, 'N', 1);
#endif

    leitura_t leituras[N_CANAIS];
    unsigned ciclos = 0;
    /* Zero: a primeira volta sonda logo, em vez de esperar cinco segundos por
     * uma resposta que o main.c ja deu no arranque. */
    int64_t proxima_sonda_sd_us = 0;
    while (1) {
        leitor_ler_dispositivo(ENDERECO, s_canais, N_CANAIS, leituras);

        for (int i = 0; i < N_CANAIS; i++) {
            int ok = strcmp(leituras[i].status, "ok") == 0;
            evento_alarme_t ev = detector_avaliar(&s_estado[i], ok, leituras[i].valor,
                                                  s_canais[i].tem_min, s_canais[i].limite_min,
                                                  s_canais[i].tem_max, s_canais[i].limite_max,
                                                  HISTERESE_N, MARGEM_SAIDA);
            if (ev.houve_evento && ev.tipo_evento == 1) s_alarme_desde[i] = esp_timer_get_time();

            /*
             * Publicar so com hora fidedigna. Um timestamp inventado circula
             * pela API e pela SPA como se fosse medicao, e depois nao ha como
             * distingui-lo de um bom — pior do que o silencio.
             */
            char ts[40];
            int tem_hora = relogio_iso8601(ts, sizeof ts) == 0;

            if (tem_hora) {
                mqtt_publicar_telemetria(s_canais[i].sensor_id, ts,
                                         s_canais[i].tipo_medida, leituras[i].valor,
                                         s_canais[i].unidade, s_canais[i].area_id,
                                         leituras[i].status);

                if (ev.houve_evento) {
                    /* Os nomes vem do contrato, nao do detector: ele fala em
                     * inteiros e o payload quer as strings que a ingestao espera. */
                    mqtt_publicar_alarme(
                        s_canais[i].sensor_id, ts, s_canais[i].area_id,
                        s_canais[i].tipo_medida,
                        ev.tipo_evento == 1 ? "entrada_alarme" : "saida_alarme",
                        ev.tipo_violacao == 1 ? "acima_limite" : "abaixo_limite",
                        leituras[i].valor,
                        s_canais[i].tem_min, s_canais[i].limite_min,
                        s_canais[i].tem_max, s_canais[i].limite_max);
                }
            }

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
                aviso_sensor(s_canais[i].sensor_id, 1);
            } else {
                ui_alarme_esconder(s_canais[i].sensor_id);
                aviso_sensor(s_canais[i].sensor_id, 0);
            }
        }

        int respondendo; unsigned erros, latencia;
        leitor_estatistica(ENDERECO, &respondendo, &erros, &latencia);
        ui_diag_atualizar(ENDERECO, respondendo, erros, latencia);

        /* MQTT ainda nao tem fonte (T10); os outros tres ja tem. */
        unsigned long sd_livre = 0;
        armazenamento_espaco_kb(&sd_livre, NULL);
        /* O `dia` nao e so decoracao da barra: o historico de alarmes carimba os
         * episodios com o que passar por aqui, e um episodio que atravesse a
         * meia-noite fica ambiguo so com a hora. */
        char dia[8], hora[16];
        relogio_dia_curto(dia, sizeof dia);
        relogio_hora_curta(hora, sizeof hora);
        ui_atualizar_status(wifi_ligado(), mqtt_ligado(), armazenamento_montado(),
                            sd_livre, dia, hora);

        ui_diag_atualizar_rede(wifi_ssid(), wifi_rssi(), mqtt_ligado(),
                               mqtt_motivo_falha(), armazenamento_montado(),
                               sd_livre, "", 0, relogio_fonte());

        /* Status retido de 30 em 30 s. E o batimento que diz a SPA que o coletor
         * existe; sem ele so o LWT falaria, e um coletor calado seria
         * indistinguivel de um coletor que nunca existiu. */
        /* Incremento fora da condicao: com dois `% n` a ler o mesmo contador, o
         * `++ciclos` escondido dentro de um deles era duas contagens por ciclo a
         * espera de acontecer. */
        ciclos++;
        if (ciclos % 30 == 0) {
            /* A versao aplicada deixou de ser zero fixo: e por ela que o Odoo ve
             * o drift entre a config desejada e a que este coletor tem mesmo. */
            mqtt_publicar_status(config_vigente()->config_version,
                                 (unsigned long)(esp_timer_get_time() / 1000000),
                                 sd_livre, wifi_rssi());
        }

        if (esp_timer_get_time() >= proxima_sonda_sd_us) {
            proxima_sonda_sd_us = esp_timer_get_time() + SD_VERIFICA_US;
            (void)armazenamento_reavaliar();
        }
        /* A faixa e o buzzer alimentam-se TODOS OS CICLOS, e nao so na transicao
         * que o reavaliar devolve. A barra de estado ja se actualiza a cada
         * segundo a partir do armazenamento_montado(); se a faixa so mudasse na
         * transicao, as duas passavam a poder discordar — e a que discorda e a
         * que ninguem esta a olhar. Uma fonte, um ritmo.
         * As duas chamadas sao baratas e idempotentes. */
        {
            int sem_cartao = !armazenamento_montado();
            ui_aviso_sem_cartao(sem_cartao);
            aviso_sistema(sem_cartao, (uint32_t)(esp_timer_get_time() / 1000));
        }

        vTaskDelay(pdMS_TO_TICKS(PERIODO_MS));
    }
}

void coleta_iniciar(void) {
    /* 8192 e nao 4096, e o numero e MEDIDO. Esta tarefa vai passar a percorrer
     * formato_linha_* -> assinador_assinar_hash -> FatFs -> SPI numa so cadeia
     * (T8), e so o assinador pediu ~3250 bytes de pico na T7
     * (uxTaskGetStackHighWaterMark deu 336 livres de 3584). Com 4096 nao sobrava
     * nada para o FatFs, cujo caminho de escrita e fundo.
     *
     * A medicao esta em test/test_target_arquivo: a suite corre numa tarefa com
     * este mesmo nome e este mesmo tamanho, exercita a cadeia inteira e imprime
     * a marca de agua no fim (linha "===PILHA==="). Baixar isto sem repetir essa
     * medicao e adivinhar. */
    xTaskCreate(tarefa_coleta, "coleta", 8192, NULL, 3, NULL);
}
