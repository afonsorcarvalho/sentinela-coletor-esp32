#include "screen_dump.h"

#include <stdio.h>
#include <string.h>

#include "touch_inject.h"

/* FreeRTOS.h primeiro: task.h recusa-se a compilar sem ele. */
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include "esp_crc.h"
#include "esp_heap_caps.h"
#include "esp_lcd_panel_rgb.h"
#include "esp_log.h"

static const char *TAG = "screen_dump";

static screen_dump_cfg_t cfg;
static uint8_t *copia;
static size_t total;

/* --------------------------------------------------------- silenciar --- */
/*
 * O problema que mata a ferramenta: o serial nao e so nosso. Qualquer tarefa
 * que escreva um byte durante os ~1 s da transmissao entra NO MEIO da imagem,
 * desloca tudo o que vem a seguir e o CRC falha. Nao e um azar raro — um log
 * periodico de 1 em 1 s cai sempre dentro da janela.
 *
 * Um filtro global em esp_log_set_vprintf resolve TODOS os ESP_LOGx de uma vez
 * — os que ja existem e os que alguem acrescentar depois — sem que o
 * componente precise de conhecer nenhum deles. E o que uma flag consultada em
 * cada sitio de log nao consegue: essa esquece sempre o proximo.
 *
 * ponytail: nao cobre printf() directo nem o LVGL com LV_LOG_PRINTF=1. O LVGL
 * so imprime a nivel WARN por default e cala-se num sistema saudavel; se um dia
 * comecar a avisar durante capturas, o caminho e LV_LOG_PRINTF=0 +
 * lv_log_register_print_cb() a encaminhar para ESP_LOGx.
 */
static vprintf_like_t log_anterior;
static volatile bool a_transmitir;

static int filtro_log(const char *fmt, va_list ap) {
    if (a_transmitir) return 0;
    return log_anterior(fmt, ap);
}

/* ------------------------------------------------------------- api --- */

esp_err_t screen_dump_iniciar(const screen_dump_cfg_t *c) {
    if (!c || !c->painel || !c->largura || !c->altura) return ESP_ERR_INVALID_ARG;
    cfg = *c;
    total = (size_t)cfg.largura * cfg.altura * 2;

    /* Buffer proprio: transmitir direto do framebuffer durante ~1 s daria
     * imagem incoerente, porque a UI continua a desenhar por baixo. */
    copia = heap_caps_malloc(total, MALLOC_CAP_SPIRAM);
    if (!copia) return ESP_ERR_NO_MEM;

    usb_serial_jtag_driver_config_t u = USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
    u.tx_buffer_size = 16 * 1024; /* o default sao 256 bytes */
    esp_err_t e = usb_serial_jtag_driver_install(&u);
    if (e != ESP_OK && e != ESP_ERR_INVALID_STATE) return e;
    usb_serial_jtag_vfs_use_driver();

    log_anterior = esp_log_set_vprintf(filtro_log);

    ESP_LOGI(TAG, "pronto: %ux%u, %u bytes por imagem",
             cfg.largura, cfg.altura, (unsigned)total);
    return ESP_OK;
}

esp_err_t screen_dump_capturar(void) {
    void *fb = NULL;
    esp_err_t e = esp_lcd_rgb_panel_get_frame_buffer(cfg.painel, 1, &fb);
    if (e != ESP_OK) return e;

    /* Cala os logs ANTES da copia. A copia demora dezenas de ms, o que da
     * tempo a um log ja a meio da escrita para acabar antes do cabecalho. */
    a_transmitir = true;

    /* Sem invalidacao de cache: nada faz DMA para dentro do framebuffer, so
     * o CPU la escreve. Todos os msync do driver RGB sao C2M. */
    if (cfg.travar) cfg.travar(cfg.ctx);
    memcpy(copia, fb, total);
    if (cfg.destravar) cfg.destravar(cfg.ctx);

    printf("\nSNAP %u %u 16\n", cfg.largura, cfg.altura);
    fflush(stdout);

    size_t enviado = 0;
    while (enviado < total) {
        size_t n = total - enviado;
        if (n > 4096) n = 4096;
        /* Tudo-ou-nada: devolve 0 ou n, nunca parcial. Timeout finito —
         * com portMAX_DELAY ficamos presos se o host parar de drenar. */
        int w = usb_serial_jtag_write_bytes(copia + enviado, n, pdMS_TO_TICKS(1000));
        if (w <= 0) {
            a_transmitir = false;
            ESP_LOGE(TAG, "host parou aos %u bytes", (unsigned)enviado);
            return ESP_ERR_TIMEOUT;
        }
        enviado += (size_t)w;
    }

    printf("\nSNAPEND %08x\n", (unsigned)esp_crc32_le(0, copia, total));
    fflush(stdout);
    a_transmitir = false;
    return ESP_OK;
}

static void tarefa_servir(void *arg) {
    (void)arg;
    /* 64 e nao 16: "DRAG 700 300 100 300" sao 20 caracteres, e com 16 o
     * dispatcher truncava o comando em silencio. */
    char linha[64];
    size_t n = 0;
    while (1) {
        uint8_t c;
        if (usb_serial_jtag_read_bytes(&c, 1, pdMS_TO_TICKS(500)) == 1) {
            if (c == '\n' || c == '\r') {
                linha[n] = 0;
                /* Um unico leitor do USB Serial/JTAG: os comandos de toque
                 * entram por aqui em vez de terem tarefa propria. */
                if (strcmp(linha, "SNAP") == 0) screen_dump_capturar();
                else if (linha[0]) touch_inject_comando(linha);
                n = 0;
            } else if (n < sizeof linha - 1) {
                linha[n++] = (char)c;
            }
        }
    }
}

void screen_dump_servir(void) {
    xTaskCreate(tarefa_servir, "snap", 4096, NULL, 2, NULL);
}
