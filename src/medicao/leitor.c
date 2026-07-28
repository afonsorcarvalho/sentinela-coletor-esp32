#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "driver/gpio.h"
#include "driver/uart.h"
#include "esp_log.h"
#include "esp_timer.h"

#include "medicao/escala.h"
#include "medicao/leitor.h"
#include "modbus/n4aib16.h"
#include "modbus/rtu.h"

static const char *TAG = "leitor";

#define REGISTOS_POR_DISPOSITIVO 16
#define TENTATIVAS 3            /* 1 mais 2 repeticoes, como o plano pede */
#define TIMEOUT_MS 500
#define MAX_ENDERECOS 8         /* mesmo tecto da tabela do diagnostico */

static int s_uart = -1;

typedef struct {
    int visto;
    int respondendo;
    unsigned erros;
    unsigned latencia_ms;
} estat_t;

static estat_t s_estat[MAX_ENDERECOS + 1];

int leitor_iniciar(int uart_num, int tx, int rx, int de_re, int baud,
                   char paridade, int stop_bits) {
    uart_config_t cfg = {
        .baud_rate = baud,
        .data_bits = UART_DATA_8_BITS,
        .parity = paridade == 'E' ? UART_PARITY_EVEN
                : paridade == 'O' ? UART_PARITY_ODD
                                  : UART_PARITY_DISABLE,
        .stop_bits = stop_bits == 2 ? UART_STOP_BITS_2 : UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    /* Buffer de RX com folga para o frame maior (37 bytes) mais lixo de
     * arranque; o driver exige >= 128. */
    /*
     * GPIO43/44 sao o U0TXD/U0RXD por omissao do ESP32-S3, e nesta placa estao
     * trocados face a esse default (43 = RX do 485, 44 = TX). O 43 nasce ligado
     * a funcao de SAIDA do UART0 no IOMUX; deixa-lo assim faz o proprio chip
     * segurar o pino, e o UART1 nunca chega a ver o que o transceptor entrega —
     * transmite-se bem e nao se recebe nada. gpio_reset_pin devolve o pino a
     * GPIO simples antes de o entregar ao UART1.
     */
    gpio_reset_pin((gpio_num_t)rx);
    gpio_reset_pin((gpio_num_t)tx);

    /* Permitir reconfigurar em runtime (a varredura de bring-up troca os pinos
     * para testar a atribuicao contraria). */
    if (s_uart >= 0) { uart_driver_delete(s_uart); s_uart = -1; }

    if (uart_driver_install(uart_num, 256, 0, 0, NULL, 0) != ESP_OK) return -1;
    if (uart_param_config(uart_num, &cfg) != ESP_OK) return -1;
    if (uart_set_pin(uart_num, tx, rx,
                     de_re >= 0 ? de_re : UART_PIN_NO_CHANGE,
                     UART_PIN_NO_CHANGE) != ESP_OK) return -1;
    /* So com DE/RE por GPIO e que o modo RS485 do driver serve. Nesta placa o
     * transceptor chaveia sozinho e ligar o modo RTS poria o driver a mexer num
     * pino que nao existe. */
    if (de_re >= 0 && uart_set_mode(uart_num, UART_MODE_RS485_HALF_DUPLEX) != ESP_OK) {
        return -1;
    }
    s_uart = uart_num;
    ESP_LOGI(TAG, "UART%d a %d %c%d, tx=%d rx=%d, direccao %s",
             uart_num, baud, paridade, stop_bits, tx, rx,
             de_re >= 0 ? "por GPIO" : "automatica");
    return 0;
}

/* Uma tentativa: devolve o numero de registos lidos, ou negativo (o mesmo
 * codigo do rtu_parse_resposta; -3 para timeout). */
static int transaccao(uint8_t endereco, uint16_t *regs, unsigned *latencia_ms) {
    uint8_t pedido[8];
    size_t n = rtu_montar_leitura(pedido, endereco, 0x04, 0x0000,
                                  REGISTOS_POR_DISPOSITIVO);

    /* Esvaziar antes de transmitir: com direccao automatica o eco do nosso
     * proprio frame pode ficar no buffer e ser lido como resposta. */
    uart_flush_input(s_uart);

    int64_t t0 = esp_timer_get_time();
    if (uart_write_bytes(s_uart, pedido, n) != (int)n) return -3;
    /* uart_write_bytes so enfileira. O Python equivalente faz ser.flush() logo a
     * seguir ao write, e sem esperar aqui o barramento pode ainda estar a ser
     * atacado quando o escravo comeca a responder. */
    uart_wait_tx_done(s_uart, pdMS_TO_TICKS(200));

    uint8_t resposta[3 + REGISTOS_POR_DISPOSITIVO * 2 + 2];
    int lidos = uart_read_bytes(s_uart, resposta, sizeof resposta,
                                pdMS_TO_TICKS(TIMEOUT_MS));

    /* Instrumento do eco. Medido a 2026-07-28 nesta placa com o barramento
     * mudo: `lidos` foi 0 em todas as tentativas, portanto o transceptor NAO
     * devolve o que transmitimos e nao ha eco a descartar. Se um dia `lidos`
     * vier 8 com os bytes do proprio pedido, o eco voltou (outra revisao de
     * placa) e a resposta tem de ser procurada depois dele.
     * `lidos` distingue "ninguem puxa a linha" (0) de "chega lixo" (>0 com bytes
     * que nao sao frame), e essa distincao guiou todo o bring-up.
     * Ligar com esp_log_level_set("leitor", ESP_LOG_DEBUG). */
    ESP_LOGD(TAG, "addr %u: lidos=%d [%02x %02x %02x %02x %02x %02x %02x %02x]",
             endereco, lidos,
             lidos > 0 ? resposta[0] : 0, lidos > 1 ? resposta[1] : 0,
             lidos > 2 ? resposta[2] : 0, lidos > 3 ? resposta[3] : 0,
             lidos > 4 ? resposta[4] : 0, lidos > 5 ? resposta[5] : 0,
             lidos > 6 ? resposta[6] : 0, lidos > 7 ? resposta[7] : 0);

    if (lidos < 5) return -3;   /* nem o frame de excepcao coube */

    *latencia_ms = (unsigned)((esp_timer_get_time() - t0) / 1000);
    return rtu_parse_resposta(resposta, (size_t)lidos, endereco, 0x04, regs,
                              REGISTOS_POR_DISPOSITIVO);
}

int leitor_ler_dispositivo(uint8_t endereco, canal_cfg_t *canais, size_t n_canais,
                           leitura_t *saida) {
    uint16_t regs[REGISTOS_POR_DISPOSITIVO];
    unsigned latencia = 0;
    int n = -3;

    for (int tentativa = 0; tentativa < TENTATIVAS; tentativa++) {
        n = transaccao(endereco, regs, &latencia);
        if (n > 0) break;
        /* Excepcao Modbus e o dispositivo a dizer que nao suporta o pedido:
         * repetir da o mesmo, e o custo e uma janela de 500 ms no barramento. */
        if (n == -2) break;
        if (endereco <= MAX_ENDERECOS) s_estat[endereco].erros++;
        /* O transporte do Pi deixa ~300 ms de silencio entre transaccoes, de
         * graca: o laco de dreno dele bloqueia o timeout inteiro depois de ja
         * ter o frame. Nao e T3.5 (3.65 ms a 9600) — e duas ordens de grandeza
         * mais, e e o unico regime em que este modulo esta provado a responder.
         * Disparar em rajada e territorio nao testado. */
        vTaskDelay(pdMS_TO_TICKS(300));
    }

    if (endereco <= MAX_ENDERECOS) {
        s_estat[endereco].visto = 1;
        s_estat[endereco].respondendo = n > 0;
        if (n > 0) s_estat[endereco].latencia_ms = latencia;
    }

    if (n <= 0) {
        for (size_t i = 0; i < n_canais; i++) {
            saida[i].valor = 0.0;
            saida[i].status = "sensor_offline";
        }
        return -1;
    }

    for (size_t i = 0; i < n_canais; i++) {
        canal_cfg_t *c = &canais[i];
        if (c->canal < 1 || c->canal > n) {
            saida[i].valor = 0.0;
            saida[i].status = "sensor_offline";
            continue;
        }
        double v = n4aib16_bruto_para_ma(regs[c->canal - 1]);
        if (c->tem_map) {
            v = escala_map(v, c->map_in[0], c->map_in[1], c->map_out[0], c->map_out[1]);
        }
        /* Filtrar antes de calibrar: o EWMA e ruido de medicao, a calibracao e
         * uma transformacao afim — a ordem inversa daria o mesmo numero, mas
         * gravaria um valor que nao e cal_ganho*nominal+cal_offset da propria
         * linha, e o validador compara isso. */
        if (c->alpha > 0.0) v = filtro_ewma(&c->ewma, v, c->alpha);
        v = escala_calibrar(v, c->cal_ganho, c->cal_offset);

        saida[i].valor = v;
        saida[i].status = escala_status(v, c->tem_faixa_min, c->faixa_min,
                                        c->tem_faixa_max, c->faixa_max);

        /* A cadeia toda numa linha. Foi assim que se conferiu a mao, contra o
         * hex cru do frame, que 0x05CB = 1483 -> 14,83 mA -> 74,15 C bate com o
         * que o vidro mostra. Vale a pena manter para a proxima calibracao.
         * Ligar com esp_log_level_set("leitor", ESP_LOG_DEBUG). */
        ESP_LOGD(TAG, "CH%u bruto=%u -> %.3f mA -> %.2f %s [%s]",
                 c->canal, regs[c->canal - 1],
                 n4aib16_bruto_para_ma(regs[c->canal - 1]),
                 v, c->unidade, saida[i].status);
    }
    return 0;
}

int leitor_sondar(uint8_t endereco, uint8_t funcao, uint16_t reg, uint16_t qtd,
                  uint8_t *buf, size_t max, int timeout_ms) {
    uint8_t pedido[8];
    size_t n = rtu_montar_leitura(pedido, endereco, funcao, reg, qtd);
    uart_flush_input(s_uart);
    if (uart_write_bytes(s_uart, pedido, n) != (int)n) return -1;
    return uart_read_bytes(s_uart, buf, max, pdMS_TO_TICKS(timeout_ms));
}

void leitor_estatistica(uint8_t endereco, int *respondendo, unsigned *erros,
                        unsigned *latencia_ms) {
    if (endereco > MAX_ENDERECOS) { *respondendo = 0; *erros = 0; *latencia_ms = 0; return; }
    *respondendo = s_estat[endereco].respondendo;
    *erros = s_estat[endereco].erros;
    *latencia_ms = s_estat[endereco].latencia_ms;
}
