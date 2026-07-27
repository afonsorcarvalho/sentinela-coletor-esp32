/*
 * UI do coletor — bring-up do painel RGB 800x480 + touch GT911.
 *
 * Pinos e timings: docs/HARDWARE.md §2/§3/§5. Os timings vieram do demo
 * oficial da Waveshare (08_lvgl_Porting/main/waveshare_rgb_lcd_port.c);
 * não deduzir do datasheet do painel.
 */
#include "ui.h"

#include <string.h>

#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_heap_caps.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_rgb.h"
#include "esp_lcd_touch_gt911.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lvgl.h"

static const char *TAG = "ui";

#define LARGURA 800
#define ALTURA 480

#define I2C_PORTA I2C_NUM_0
#define PINO_SDA 8
#define PINO_SCL 9
#define PINO_TOQUE_INT 4 /* nível no boot escolhe o endereço do GT911: 0 -> 0x5D */

/* CH422G: não tem registrador — o "endereço" I2C é o comando. Ver CH422G.h do
 * demo 05_IO_Test e o datasheet CH422G linkado na wiki. */
#define CH422G_MODO 0x24
#define CH422G_MODO_IO_OE 0x01 /* IO0..IO7 em modo saída */
#define CH422G_SAIDA_IO 0x38

#define EXIO1_TP_RST 0x02
#define EXIO2_LCD_BL 0x04
#define EXIO3_LCD_RST 0x08
#define EXIO4_SD_CS 0x10

/* SD_CS é activo baixo: nasce alto para deixar o cartão deseleccionado. */
static uint8_t estado_exio = EXIO4_SD_CS;

static i2c_master_bus_handle_t barramento;
static i2c_master_dev_handle_t ch422g_modo, ch422g_io;
static esp_lcd_panel_handle_t painel;
static esp_lcd_touch_handle_t toque;

static void ch422g_escrever(i2c_master_dev_handle_t dev, uint8_t valor) {
    ESP_ERROR_CHECK(i2c_master_transmit(dev, &valor, 1, 1000));
}

static void exio_definir(uint8_t mascara, int alto) {
    if (alto) {
        estado_exio |= mascara;
    } else {
        estado_exio &= (uint8_t)~mascara;
    }
    ch422g_escrever(ch422g_io, estado_exio);
}

static void adicionar_dispositivo(uint8_t endereco, i2c_master_dev_handle_t *saida) {
    i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = endereco,
        .scl_speed_hz = 400000,
    };
    ESP_ERROR_CHECK(i2c_master_bus_add_device(barramento, &cfg, saida));
}

static void i2c_iniciar(void) {
    i2c_master_bus_config_t cfg = {
        .i2c_port = I2C_PORTA,
        .sda_io_num = PINO_SDA,
        .scl_io_num = PINO_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    ESP_ERROR_CHECK(i2c_new_master_bus(&cfg, &barramento));
    adicionar_dispositivo(CH422G_MODO, &ch422g_modo);
    adicionar_dispositivo(CH422G_SAIDA_IO, &ch422g_io);
}

/* Reset do painel e do touch pelo expansor. O GT911 lê o pino INT durante a
 * subida do RST para escolher o endereço; INT em 0 => 0x5D (o que a wiki mostra). */
static void resetar_painel_e_toque(void) {
    gpio_config_t io = {
        .pin_bit_mask = 1ULL << PINO_TOQUE_INT,
        .mode = GPIO_MODE_OUTPUT,
        .intr_type = GPIO_INTR_DISABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&io));
    gpio_set_level(PINO_TOQUE_INT, 0);

    ch422g_escrever(ch422g_modo, CH422G_MODO_IO_OE);

    /* TP_RST e LCD_RST em baixo, backlight apagado. */
    estado_exio = EXIO4_SD_CS;
    ch422g_escrever(ch422g_io, estado_exio);
    vTaskDelay(pdMS_TO_TICKS(100));

    exio_definir(EXIO1_TP_RST | EXIO3_LCD_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(200));
}

static void painel_iniciar(void) {
    esp_lcd_rgb_panel_config_t cfg = {
        .clk_src = LCD_CLK_SRC_DEFAULT,
        .timings = {
            .pclk_hz = 16 * 1000 * 1000,
            .h_res = LARGURA,
            .v_res = ALTURA,
            .hsync_pulse_width = 4,
            .hsync_back_porch = 8,
            .hsync_front_porch = 8,
            .vsync_pulse_width = 4,
            .vsync_back_porch = 8,
            .vsync_front_porch = 8,
            .flags = {.pclk_active_neg = 1},
        },
        .data_width = 16,
        .bits_per_pixel = 16,
        .num_fbs = 1,
        .bounce_buffer_size_px = LARGURA * 10,
        .dma_burst_size = 64,
        .hsync_gpio_num = 46,
        .vsync_gpio_num = 3,
        .de_gpio_num = 5,
        .pclk_gpio_num = 7,
        .disp_gpio_num = -1, /* DISP é EXIO2 do CH422G, não GPIO */
        /* DATA0..15 = B3..B7, G2..G7, R3..R7 */
        .data_gpio_nums = {14, 38, 18, 17, 10, 39, 0, 45, 48, 47, 21, 1, 2, 42, 41, 40},
        .flags = {.fb_in_psram = 1},
    };
    ESP_ERROR_CHECK(esp_lcd_new_rgb_panel(&cfg, &painel));
    ESP_ERROR_CHECK(esp_lcd_panel_init(painel));
}

static void toque_iniciar(void) {
    esp_lcd_panel_io_handle_t io = NULL;
    esp_lcd_panel_io_i2c_config_t io_cfg = ESP_LCD_TOUCH_IO_I2C_GT911_CONFIG();
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_i2c(barramento, &io_cfg, &io));

    /* int_gpio_num = -1: GPIO4 já foi usado como saída para escolher o endereço,
     * e o GT911 é lido por polling. rst_gpio_num = -1: RST é EXIO1, já feito. */
    esp_lcd_touch_config_t cfg = {
        .x_max = LARGURA,
        .y_max = ALTURA,
        .rst_gpio_num = -1,
        .int_gpio_num = -1,
    };
    ESP_ERROR_CHECK(esp_lcd_touch_new_i2c_gt911(io, &cfg, &toque));
}

/* ponytail: pinta por linhas em vez de escrever no framebuffer da PSRAM — o
 * draw_bitmap já trata cache e bounce buffer. Só corre no boot. */
static void pintar(uint16_t cor_rgb565) {
    const int linhas = 8;
    uint16_t *buf = heap_caps_malloc(LARGURA * linhas * sizeof(uint16_t), MALLOC_CAP_DMA);
    ESP_ERROR_CHECK(buf ? ESP_OK : ESP_ERR_NO_MEM);
    for (int i = 0; i < LARGURA * linhas; i++) {
        buf[i] = cor_rgb565;
    }
    for (int y = 0; y < ALTURA; y += linhas) {
        ESP_ERROR_CHECK(esp_lcd_panel_draw_bitmap(painel, 0, y, LARGURA, y + linhas, buf));
    }
    free(buf);
}

static uint32_t agora_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }

static void descarregar(lv_display_t *disp, const lv_area_t *area, uint8_t *pixels) {
    /* Sem câmara no CI, este log é a única prova de que o LVGL desenhou. */
    static int n;
    if (n < 3) {
        ESP_LOGI(TAG, "lvgl flush #%d area %d,%d-%d,%d", n, (int)area->x1, (int)area->y1,
                 (int)area->x2, (int)area->y2);
    }
    n++;
    esp_lcd_panel_draw_bitmap(painel, area->x1, area->y1, area->x2 + 1, area->y2 + 1,
                              pixels);
    lv_display_flush_ready(disp);
}

static void ler_toque(lv_indev_t *indev, lv_indev_data_t *dados) {
    esp_lcd_touch_point_data_t ponto;
    uint8_t n = 0;
    esp_err_t erro = esp_lcd_touch_read_data(toque);
    /* Sem isto, "GT911 mudo" e "ninguém tocou" dão o mesmo silêncio no console. */
    static int primeira = 1;
    if (primeira) {
        primeira = 0;
        ESP_LOGI(TAG, "gt911 primeira leitura: %s", esp_err_to_name(erro));
    }
    if (erro == ESP_OK &&
        esp_lcd_touch_get_data(toque, &ponto, &n, 1) == ESP_OK && n > 0) {
        dados->point.x = ponto.x;
        dados->point.y = ponto.y;
        dados->state = LV_INDEV_STATE_PRESSED;
        ESP_LOGI(TAG, "toque x=%u y=%u forca=%u", ponto.x, ponto.y, ponto.strength);
    } else {
        dados->state = LV_INDEV_STATE_RELEASED;
    }
}

/* ponytail: uma tarefa só mexe no LVGL, por isso não há mutex. Quando o
 * dashboard for actualizado de fora (Task 13 step 3) passa a precisar de um. */
static void tarefa_lvgl(void *arg) {
    while (1) {
        lv_timer_handler();
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}

static void lvgl_iniciar(void) {
    lv_init();
    lv_tick_set_cb(agora_ms);

    lv_display_t *disp = lv_display_create(LARGURA, ALTURA);
    lv_display_set_flush_cb(disp, descarregar);

    /* Render parcial em SRAM interna: o draw_bitmap copia daqui para o
     * framebuffer da PSRAM.
     * ponytail: 2 x 20 linhas = 64 KB de SRAM interna. Chega para o dashboard
     * e deixa RAM para o mbedtls do MQTT (T10). Se a UI ficar lenta, subir as
     * linhas ou passar para render directo no framebuffer. */
    const size_t bytes = LARGURA * 20 * sizeof(uint16_t);
    void *b1 = heap_caps_malloc(bytes, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    void *b2 = heap_caps_malloc(bytes, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    ESP_ERROR_CHECK((b1 && b2) ? ESP_OK : ESP_ERR_NO_MEM);
    lv_display_set_buffers(disp, b1, b2, bytes, LV_DISPLAY_RENDER_MODE_PARTIAL);

    lv_indev_t *indev = lv_indev_create();
    lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(indev, ler_toque);

    /* Mesmo azul do teste do painel: se o ecrã ficar azul mas sem texto, o
     * problema é o LVGL; se ficar preto, é o painel. */
    lv_obj_set_style_bg_color(lv_screen_active(), lv_color_hex(0x0000FF), 0);

    lv_obj_t *rotulo = lv_label_create(lv_screen_active());
    lv_label_set_text(rotulo, "Sentinela");
    lv_obj_set_style_text_font(rotulo, &lv_font_montserrat_28, 0);
    lv_obj_set_style_text_color(rotulo, lv_color_white(), 0);
    lv_obj_center(rotulo);

    xTaskCreate(tarefa_lvgl, "lvgl", 8192, NULL, 4, NULL);
}

void ui_iniciar(void) {
    i2c_iniciar();
    resetar_painel_e_toque();
    painel_iniciar();
    toque_iniciar();

    pintar(0x001F); /* azul sólido: prova que o painel subiu, antes do LVGL */
    exio_definir(EXIO2_LCD_BL, 1);

    lvgl_iniciar();
    ESP_LOGI(TAG, "painel, toque e LVGL prontos");
}
