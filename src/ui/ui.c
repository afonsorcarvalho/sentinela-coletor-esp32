/*
 * UI do coletor — bring-up do painel RGB 800x480 + touch GT911.
 *
 * Pinos e timings: docs/HARDWARE.md §2/§3/§5. Os timings vieram do demo
 * oficial da Waveshare (08_lvgl_Porting/main/waveshare_rgb_lcd_port.c);
 * não deduzir do datasheet do painel.
 */
#include "ui.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "ui_calc.h"
#include "ui_historico_dados.h"
#include "ui_interno.h"
#include "ui_tema.h"

/* FreeRTOS.h primeiro: semphr.h e task.h recusam-se a compilar sem ele. */
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_heap_caps.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_rgb.h"
#include "esp_lcd_touch_gt911.h"
#include "esp_log.h"
#include "esp_task_wdt.h"
#include "esp_timer.h"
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
#define CH422G_SAIDA_OD 0x23

#define EXIO1_TP_RST 0x02
#define EXIO2_LCD_BL 0x04
#define EXIO3_LCD_RST 0x08
#define EXIO4_SD_CS 0x10

/* SD_CS é activo baixo: nasce alto para deixar o cartão deseleccionado. */
static uint8_t estado_exio = EXIO4_SD_CS;

static i2c_master_bus_handle_t barramento;
static i2c_master_dev_handle_t ch422g_modo, ch422g_io, ch422g_od;
static uint8_t estado_od;
static esp_lcd_panel_handle_t painel;
static esp_lcd_touch_handle_t toque;

static void ch422g_escrever(i2c_master_dev_handle_t dev, uint8_t valor) {
    ESP_ERROR_CHECK(i2c_master_transmit(dev, &valor, 1, 1000));
}

/*
 * O CH422G escreve os oito IO de uma vez, e neste byte moram o reset do painel,
 * o reset do touch, o backlight e o CS do cartao SD. Quem escrever sem ler o
 * shadow apaga o ecra. Como o SD passou a mexer no EXIO4 a partir da tarefa de
 * armazenamento, o read-modify-write deixou de ser exclusivo do arranque e
 * precisa de exclusao mutua.
 */
static SemaphoreHandle_t exio_mutex;

static void exio_definir(uint8_t mascara, int alto) {
    if (exio_mutex) xSemaphoreTake(exio_mutex, portMAX_DELAY);
    if (alto) {
        estado_exio |= mascara;
    } else {
        estado_exio &= (uint8_t)~mascara;
    }
    ch422g_escrever(ch422g_io, estado_exio);
    if (exio_mutex) xSemaphoreGive(exio_mutex);
}

void ui_exio_sd_cs(int baixo) {
    if (!ch422g_io) return;
    if (exio_mutex) xSemaphoreTake(exio_mutex, portMAX_DELAY);
    if (baixo) {
        estado_exio &= (uint8_t)~EXIO4_SD_CS;
    } else {
        estado_exio |= EXIO4_SD_CS;
    }
    /* Sem ESP_ERROR_CHECK: isto corre por cada comando SD, e abortar a placa
     * por causa de um tropecao no I2C seria pior do que a transaccao falhar e o
     * driver do cartao repetir. */
    (void)i2c_master_transmit(ch422g_io, &estado_exio, 1, 100);
    if (exio_mutex) xSemaphoreGive(exio_mutex);
}

void ui_saida_isolada(int indice, int ligado) {
    if (!ch422g_od || indice < 0 || indice > 1) return;
    uint8_t bit = (uint8_t)(1u << indice);
    if (ligado) {
        estado_od |= bit;
    } else {
        estado_od &= (uint8_t)~bit;
    }
    /* Sem ESP_ERROR_CHECK: uma falha de I2C aqui nao pode derrubar o aparelho.
     * Um buzzer mudo e mau; um coletor em panico por causa do buzzer e pior. */
    (void)i2c_master_transmit(ch422g_od, &estado_od, 1, 100);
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
    exio_mutex = xSemaphoreCreateMutex();
    ESP_ERROR_CHECK(i2c_new_master_bus(&cfg, &barramento));
    adicionar_dispositivo(CH422G_MODO, &ch422g_modo);
    adicionar_dispositivo(CH422G_SAIDA_IO, &ch422g_io);
    adicionar_dispositivo(CH422G_SAIDA_OD, &ch422g_od);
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

/* IRAM_ATTR obrigatorio: com CONFIG_LCD_RGB_ISR_IRAM_SAFE o driver recusa
 * callbacks em flash ("on_vsync callback not in IRAM") e o ESP_ERROR_CHECK
 * poe a placa em boot loop. Faz sentido — a opcao existe para a ISR correr
 * com a cache desligada, e um callback em flash anularia isso. */
static bool IRAM_ATTR ao_vsync(esp_lcd_panel_handle_t p,
                               const esp_lcd_rgb_panel_event_data_t *e, void *ctx);
static bool IRAM_ATTR ao_quadro_completo(esp_lcd_panel_handle_t p,
                                         const esp_lcd_rgb_panel_event_data_t *e,
                                         void *ctx);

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
        /* Dois framebuffers: com um so, o LVGL escreve no mesmo sitio de onde o
         * painel esta a ler, e ve-se a varredura do redesenho a descer pelo
         * ecra. Com dois, o driver troca o buffer activo no limite do quadro
         * (esp_lcd_panel_rgb.c: bb_fb_index = cur_fb_index) e a imagem so muda
         * entre quadros. Custa 2 x 768 KB de PSRAM, dos 8 MB que temos. */
        .num_fbs = 2,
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

    esp_lcd_rgb_panel_event_callbacks_t cb = {.on_vsync = ao_vsync,
                                              .on_frame_buf_complete = ao_quadro_completo};
    ESP_ERROR_CHECK(esp_lcd_rgb_panel_register_event_callbacks(painel, &cb, NULL));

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

/* --------------------------------------------------------- instrumentação --- */
/*
 * Dois números diferentes, e confundi-los leva a diagnosticar o problema errado:
 *
 *   vsync/s  — ritmo a que o PAINEL varre o vidro. Depende só dos timings do
 *              RGB, não do LVGL. Esperado: pclk / (htotal * vtotal) =
 *              16e6 / (820 * 500) = 39.0 Hz. Se este numero oscilar, o DMA
 *              esta a perder sincronismo — e a causa e banda, nao desenho.
 *   flush/s  — quanto o LVGL esta a redesenhar. px/s diz o tamanho da area.
 *              Um ecra inteiro sao 384000 px.
 */
static volatile uint32_t cont_vsync, cont_flush, cont_px;

static bool IRAM_ATTR ao_vsync(esp_lcd_panel_handle_t p,
                               const esp_lcd_rgb_panel_event_data_t *e, void *ctx) {
    (void)p; (void)e; (void)ctx;
    cont_vsync++;
    return false;
}

/*
 * O VSYNC sozinho nao chega, e isso custou-me uma leitura errada: e gerado pelo
 * periferico LCD e corre livre, portanto continua a bater 39 Hz mesmo com o DMA
 * a entregar os pixeis deslocados — que e precisamente a imagem a rolar. Mede o
 * metronomo, nao quem toca.
 *
 * Este conta quadros COMPLETOS entregues ao DMA. Os dois relogios tem de andar
 * 1:1. Se as entregas ficarem atras do VSYNC, ha escorregamento, e e ai que a
 * imagem comeca a andar para cima ou para baixo.
 */
static volatile uint32_t cont_quadro;

static bool IRAM_ATTR ao_quadro_completo(esp_lcd_panel_handle_t p,
                                         const esp_lcd_rgb_panel_event_data_t *e,
                                         void *ctx) {
    (void)p; (void)e; (void)ctx;
    cont_quadro++;
    return false;
}

/* Dividir pelo tempo REAL decorrido, nao assumir 1000 ms. Esta tarefa corre em
 * prioridade baixa e chega a atrasar-se 170 ms; assumir a janela nominal
 * inflaciona a taxa e faz parecer que o painel acelerou. Quase me enganou. */
static void tarefa_metricas(void *arg) {
    (void)arg;
    int64_t anterior = esp_timer_get_time();
    while (1) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        int64_t agora = esp_timer_get_time();
        float s = (agora - anterior) / 1e6f;
        anterior = agora;

        uint32_t v = cont_vsync, f = cont_flush, px = cont_px, q = cont_quadro;
        cont_vsync = cont_flush = cont_px = cont_quadro = 0;
        ESP_LOGI(TAG, "metricas: vsync=%.1f quadros=%.1f desvio=%+d | flush=%.0f/s %.2f ecras/s",
                 v / s, q / s, (int)q - (int)v, f / s,
                 px / (float)(LARGURA * ALTURA) / s);
    }
}

/* Em modo directo o LVGL desenha nos proprios framebuffers e chama isto uma vez
 * por area alterada. So a ultima chamada do quadro e que interessa: e ai que se
 * manda o driver trocar o buffer activo, passando-lhe o inicio do buffer onde o
 * LVGL acabou de desenhar. Trocar a meio mostraria um quadro incompleto. */
static void descarregar(lv_display_t *disp, const lv_area_t *area, uint8_t *pixels) {
    cont_flush++;
    cont_px += (uint32_t)(area->x2 - area->x1 + 1) * (uint32_t)(area->y2 - area->y1 + 1);
    if (lv_display_flush_is_last(disp)) {
        esp_lcd_panel_draw_bitmap(painel, 0, 0, LARGURA, ALTURA, pixels);
    }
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
        ui_marcar_toque();
    } else {
        dados->state = LV_INDEV_STATE_RELEASED;
    }
}

/* ---------------------------------------------------------------- shell --- */

ui_sensor_t ui_sensores[UI_MAX_SENSORES];
size_t ui_n_sensores;

/* O dashboard é actualizado de fora (leitor, MQTT, gerador de teste), então o
 * mutex prometido no bring-up passou a ser necessário. Recursivo porque uma
 * tela chama outra já com o lock tomado. */
static SemaphoreHandle_t trava;
static lv_obj_t *conteudo;
static lv_obj_t *rot_wifi, *rot_mqtt, *rot_sd, *rot_hora, *rot_pagina;
static lv_obj_t *faixa_aviso;
static uint32_t ultimo_toque_ms;

void ui_lock(void) { xSemaphoreTakeRecursive(trava, portMAX_DELAY); }
void ui_unlock(void) { xSemaphoreGiveRecursive(trava); }

esp_lcd_panel_handle_t ui_painel(void) { return painel; }
void ui_travar_para_captura(void *ctx) { (void)ctx; ui_lock(); }
void ui_destravar_para_captura(void *ctx) { (void)ctx; ui_unlock(); }

uint32_t ui_agora_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }
lv_obj_t *ui_camada_conteudo(void) { return conteudo; }

void ui_marcar_toque(void) { ultimo_toque_ms = ui_agora_ms(); }

/* Retoma so ui_retoma_s depois do ultimo toque. Enquanto o dedo anda na tela,
 * nada se mexe — alvo em movimento faz abrir o alarme errado.
 *
 * Zero significa "nunca ninguem tocou", nao "tocou no instante 0" — sem esta
 * distincao o movimento fica bloqueado ate aos ui_retoma_s de uptime, e o
 * carrossel parecia partido no arranque estando a funcionar como escrito.
 * O prazo vem de ui_retoma_s (configuravel pelo Odoo, §7 do spec) e nao de um
 * #define local: duas fontes de verdade para o mesmo numero divergem sempre. */
int ui_movimento_permitido(void) {
    if (ultimo_toque_ms == 0) return 1;
    return (ui_agora_ms() - ultimo_toque_ms) > ui_retoma_s * 1000;
}

ui_sensor_t *ui_buscar_sensor(const char *sensor_id) {
    for (size_t i = 0; i < ui_n_sensores; i++) {
        if (ui_sensores[i].usado && strcmp(ui_sensores[i].sensor_id, sensor_id) == 0) {
            return &ui_sensores[i];
        }
    }
    return NULL;
}

static void montar_barra_superior(lv_obj_t *tela) {
    lv_obj_t *barra = lv_obj_create(tela);
    lv_obj_set_size(barra, UI_LARGURA_PAINEL, ALTURA_BARRA);
    lv_obj_align(barra, LV_ALIGN_TOP_MID, 0, 0);
    ui_estilo_cartao(barra);
    lv_obj_set_style_radius(barra, 0, 0);
    lv_obj_set_style_border_side(barra, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_pad_hor(barra, 14, 0);

    rot_wifi = ui_rotulo(barra, LV_SYMBOL_WIFI " --", &lv_font_montserrat_16, COR_OFFLINE);
    lv_obj_align(rot_wifi, LV_ALIGN_LEFT_MID, 0, 0);
    rot_mqtt = ui_rotulo(barra, LV_SYMBOL_UPLOAD " --", &lv_font_montserrat_16, COR_OFFLINE);
    lv_obj_align(rot_mqtt, LV_ALIGN_LEFT_MID, 110, 0);
    rot_sd = ui_rotulo(barra, LV_SYMBOL_SD_CARD " --", &lv_font_montserrat_16, COR_TEXTO_FRACO);
    lv_obj_align(rot_sd, LV_ALIGN_LEFT_MID, 230, 0);
    rot_hora = ui_rotulo(barra, "--:--:--", &lv_font_montserrat_20, COR_TEXTO);
    lv_obj_align(rot_hora, LV_ALIGN_RIGHT_MID, 0, 0);
}

static void montar_rodape(lv_obj_t *tela) {
    lv_obj_t *rodape = lv_obj_create(tela);
    lv_obj_set_size(rodape, UI_LARGURA_PAINEL, ALTURA_RODAPE);
    lv_obj_align(rodape, LV_ALIGN_BOTTOM_MID, 0, 0);
    ui_estilo_cartao(rodape);
    lv_obj_set_style_radius(rodape, 0, 0);
    lv_obj_set_style_border_side(rodape, LV_BORDER_SIDE_TOP, 0);
    lv_obj_set_style_pad_hor(rodape, 14, 0);

    lv_obj_t *id = ui_rotulo(rodape, "COL-TEST-01", &lv_font_montserrat_16, COR_TEXTO_FRACO);
    lv_obj_align(id, LV_ALIGN_LEFT_MID, 0, 0);

    rot_pagina = ui_rotulo(rodape, "1/1", &lv_font_montserrat_16, COR_TEXTO_FRACO);
    lv_obj_align(rot_pagina, LV_ALIGN_RIGHT_MID, 0, 0);
}

/* Com uma pagina so, o indicador desaparece em vez de dizer "1/1": nada roda,
 * e um contador parado a anunciar que nao ha nada para contar so faz o olho
 * perguntar o que perdeu (§4 do spec). */
void ui_mostrar_pagina(size_t atual, size_t total) {
    if (!rot_pagina) return;
    if (total < 2) {
        lv_obj_add_flag(rot_pagina, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    lv_obj_clear_flag(rot_pagina, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text_fmt(rot_pagina, "%u/%u", (unsigned)(atual + 1), (unsigned)total);
}

/* Puxador da gaveta: 16 px, sempre visivel, coluna propria a esquerda para a
 * largura da grade bater com o ui_calc_largura_grade. O comportamento (toque e
 * arrasto) vem da gaveta; aqui so se cria a faixa e se lha entrega. */
static void montar_puxador(lv_obj_t *tela) {
    lv_obj_t *p = lv_obj_create(tela);
    lv_obj_set_size(p, UI_LARGURA_PUXADOR, ALTURA_CONTEUDO);
    lv_obj_align(p, LV_ALIGN_TOP_LEFT, 0, ALTURA_BARRA);
    ui_estilo_cartao(p);
    lv_obj_set_style_radius(p, 0, 0);
    lv_obj_set_style_border_side(p, LV_BORDER_SIDE_RIGHT, 0);
    lv_obj_set_style_pad_all(p, 0, 0);

    lv_obj_t *marca = lv_obj_create(p);
    lv_obj_set_size(marca, 2, 52);
    lv_obj_set_style_bg_color(marca, lv_color_hex(0x4B525C), 0);
    lv_obj_set_style_border_width(marca, 0, 0);
    lv_obj_set_style_radius(marca, 1, 0);
    /* Um lv_obj nasce clicavel (lv_obj.c: obj->flags = LV_OBJ_FLAG_CLICKABLE),
     * e a marca ocupa justamente o centro do puxador — o sitio onde o dedo
     * pousa. Sem isto, o toque mais natural era o unico que nao abria a gaveta. */
    lv_obj_clear_flag(marca, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_center(marca);

    ui_gaveta_ligar_puxador(p);
}

static void montar_shell(void) {
    lv_obj_t *tela = lv_screen_active();
    lv_obj_set_style_bg_color(tela, lv_color_hex(COR_FUNDO), 0);
    lv_obj_set_style_pad_all(tela, 0, 0);
    lv_obj_clear_flag(tela, LV_OBJ_FLAG_SCROLLABLE);

    montar_barra_superior(tela);
    montar_rodape(tela);
    montar_puxador(tela);

    conteudo = lv_obj_create(tela);
    lv_obj_set_size(conteudo, UI_LARGURA_PAINEL - UI_LARGURA_PUXADOR, ALTURA_CONTEUDO);
    lv_obj_align(conteudo, LV_ALIGN_TOP_LEFT, UI_LARGURA_PUXADOR, ALTURA_BARRA);
    lv_obj_set_style_bg_opa(conteudo, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(conteudo, 0, 0);
    lv_obj_set_style_pad_all(conteudo, 0, 0);
    lv_obj_clear_flag(conteudo, LV_OBJ_FLAG_SCROLLABLE);

    ui_dashboard_criar(conteudo);
    /* Depois do dashboard: a coluna sobrepoe-se a grade quando entra. */
    ui_alarmes_criar(conteudo);

    /* Na tela e por ultimo: a gaveta cobre tudo, incluindo barra e rodape, e
     * fica fora do conteudo que o dashboard limpa a cada reconstrucao. */
    ui_gaveta_criar(tela);
    /* A tela nasce depois da gaveta e fica por cima dela na ordem dos filhos;
     * nao faz diferenca, porque abrir a gaveta traz o veu e o painel para a
     * frente, e mostrar a tela cheia faz o mesmo por ela. */
    ui_gaveta_registrar_destino("Diagnostico", "", ui_diag_criar(tela), 0);
    ui_gaveta_registrar_destino("Configuracao", "PIN", ui_config_criar(tela), 0);
    /* O item "Historico" estava registado como futuro exactamente a espera
     * disto. Passa a "Alarmes", que e o nome que o Afonso escolheu e o que a
     * tela de facto mostra. */
    ui_gaveta_registrar_destino("Alarmes", "", ui_historico_criar(tela), 0);
    ui_gaveta_registrar_destino("Sobre", "futuro", NULL, 1);

    /* Tela cheia como as outras, mas sem entrada no menu: abre-se tocando num
     * tile. Criada depois da gaveta so por arrumacao — quem a mostra ja a traz
     * para a frente. */
    ui_detalhe_criar(tela);
}

static void tarefa_lvgl(void *arg) {
    /*
     * WATCHDOG — INSCRICAO DESTA TAREFA. Ver a nota gemea em coleta.c e a conta
     * do timeout em sdkconfig.defaults.
     *
     * Porque ESTA, alem da coleta: e a UNICA tarefa que pode morrer sem levar a
     * coleta atras. Ela corre a prioridade 4, acima da coleta (3), portanto
     * qualquer bloqueio dela que consuma CPU ja esfomeava a coleta e o cao
     * disparava por la; o que so ela apanha e o outro modo — ficar presa a
     * espera de algo (a trava do LVGL, o vsync do painel RGB) sem gastar ciclo
     * nenhum. Nesse caso a coleta continua a gravar e o operador fica com a
     * TELA CONGELADA, que foi literalmente o que o Afonso encontrou em
     * 2026-08-02 as 19:13. Um coletor em hospital cujo vidro mente e um coletor
     * avariado, mesmo que o cartao esteja limpo.
     *
     * E SEGURO inscreve-la porque o maior bloqueio legitimo dela e tres ordens
     * de grandeza abaixo do timeout: nenhum caminho da UI toca no cartao
     * (verificado — nao ha fopen nem armazenamento_* em src/ui/), portanto ela
     * NUNCA espera pelo mutex de volume do FatFs, que e a fonte dos 20-21 s que
     * mordem a coleta. O maior detentor da trava do LVGL e o memcpy de 768 000
     * bytes do screen_dump (dezenas de ms), e a captura larga a trava ANTES de
     * transmitir. Cadencia normal: 5 a 20 ms.
     */
    if (esp_task_wdt_add(NULL) != ESP_OK) {
        ESP_LOGE(TAG, "lvgl NAO entrou no watchdog: uma tela congelada volta a "
                      "depender de alguem a ver a tela");
    }

    while (1) {
        esp_task_wdt_reset();
        ui_lock();
        ui_dashboard_aplicar_pendente();
        uint32_t espera = lv_timer_handler();
        ui_unlock();
        if (espera > 20) espera = 20;
        vTaskDelay(pdMS_TO_TICKS(espera < 5 ? 5 : espera));
    }
}

/* Ultimo relogio recebido. E a unica nocao de hora de parede que a UI tem: nao
 * ha RTC ligado nem NTP ate a T15. Quem carimba episodios le daqui. */
static char relogio_dia[UI_HIST_DIA] = "--/--";
static char relogio_hora[UI_HIST_HORA] = "--:--:--";

const char *ui_relogio_dia(void) { return relogio_dia; }
const char *ui_relogio_hora(void) { return relogio_hora; }

void ui_atualizar_status(int wifi_ok, int mqtt_ok, int sd_ok,
                         unsigned long sd_livre_kb,
                         const char *dia, const char *hora) {
    ui_lock();
    lv_label_set_text_fmt(rot_wifi, LV_SYMBOL_WIFI " %s", wifi_ok ? "OK" : "--");
    lv_obj_set_style_text_color(rot_wifi, lv_color_hex(wifi_ok ? COR_OK : COR_OFFLINE), 0);
    lv_label_set_text_fmt(rot_mqtt, LV_SYMBOL_UPLOAD " %s", mqtt_ok ? "OK" : "--");
    lv_obj_set_style_text_color(rot_mqtt, lv_color_hex(mqtt_ok ? COR_OK : COR_OFFLINE), 0);
    if (sd_ok) {
        lv_label_set_text_fmt(rot_sd, LV_SYMBOL_SD_CARD " %lu MB", sd_livre_kb / 1024UL);
        lv_obj_set_style_text_color(rot_sd, lv_color_hex(COR_TEXTO_FRACO), 0);
    } else {
        lv_label_set_text(rot_sd, LV_SYMBOL_SD_CARD " sem cartao");
        lv_obj_set_style_text_color(rot_sd, lv_color_hex(COR_ALARME), 0);
    }
    lv_label_set_text(rot_hora, hora ? hora : "--:--:--");
    if (dia && *dia) snprintf(relogio_dia, sizeof relogio_dia, "%s", dia);
    if (hora && *hora) snprintf(relogio_hora, sizeof relogio_hora, "%s", hora);
    ui_unlock();
}

/*
 * Na lv_layer_top() e nao na tela: as telas cheias (diagnostico, historico,
 * configuracao) sao objectos opacos de 800x480 que tapam TUDO, barra incluida.
 * Uma faixa na camada de conteudo ficava escondida exactamente quando o tecnico
 * esta a investigar porque e que nao ha dados.
 *
 * O texto diz a CONSEQUENCIA e nao o facto. O facto — "sem cartao" — ja esta na
 * barra; o que faz alguem agir e saber que as leituras nao estao a ser gravadas.
 *
 * Sem botao para dispensar, de proposito: um aviso que se pode calar e um aviso
 * que se cala, e este marca perda de prova.
 */
void ui_aviso_sem_cartao(int sem_cartao) {
    ui_lock();
    if (!faixa_aviso) {
        faixa_aviso = lv_obj_create(lv_layer_top());
        lv_obj_set_size(faixa_aviso, UI_LARGURA_PAINEL, 32);
        /* Abaixo da barra e nao em y=0: a barra tem ALTURA_BARRA e as duas
         * sobrepunham-se, tapando o "sem cartao" que a barra ja escreve. E a
         * camada, nao a posicao, que faz a faixa sobreviver as telas cheias. */
        lv_obj_align(faixa_aviso, LV_ALIGN_TOP_MID, 0, ALTURA_BARRA);
        lv_obj_set_style_bg_color(faixa_aviso, lv_color_hex(COR_ALARME_FUNDO), 0);
        lv_obj_set_style_bg_opa(faixa_aviso, LV_OPA_COVER, 0);
        lv_obj_set_style_border_color(faixa_aviso, lv_color_hex(COR_ALARME), 0);
        lv_obj_set_style_border_width(faixa_aviso, 1, 0);
        lv_obj_set_style_radius(faixa_aviso, 0, 0);
        lv_obj_set_style_pad_all(faixa_aviso, 0, 0);
        /* Sem CLICKABLE: a faixa nao rouba o toque ao que estiver por baixo. */
        lv_obj_remove_flag(faixa_aviso, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_remove_flag(faixa_aviso, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_t *r = ui_rotulo(faixa_aviso,
                                LV_SYMBOL_WARNING
                                "  SEM CARTAO SD - as leituras NAO estao a ser gravadas",
                                &lv_font_montserrat_16, COR_ALARME);
        lv_obj_center(r);
        lv_obj_add_flag(faixa_aviso, LV_OBJ_FLAG_HIDDEN);
    }
    if (sem_cartao) {
        lv_obj_remove_flag(faixa_aviso, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(faixa_aviso, LV_OBJ_FLAG_HIDDEN);
    }
    ui_unlock();
}

static void lvgl_iniciar(void) {
    lv_init();
    lv_tick_set_cb(ui_agora_ms);

    lv_display_t *disp = lv_display_create(LARGURA, ALTURA);
    lv_display_set_flush_cb(disp, descarregar);

    /* Render DIRECTO nos dois framebuffers do painel, em vez de parcial em SRAM.
     * O LVGL desenha no buffer que nao esta a ser mostrado; o descarregar()
     * manda trocar. Sem isto ve-se a varredura do redesenho a descer pelo ecra.
     * Liberta tambem os 64 KB de SRAM interna que os buffers parciais ocupavam,
     * que fazem falta ao mbedtls do MQTT (T10). */
    void *fb0 = NULL, *fb1 = NULL;
    ESP_ERROR_CHECK(esp_lcd_rgb_panel_get_frame_buffer(painel, 2, &fb0, &fb1));
    lv_display_set_buffers(disp, fb0, fb1, LARGURA * ALTURA * sizeof(uint16_t),
                           LV_DISPLAY_RENDER_MODE_DIRECT);

    lv_indev_t *indev = lv_indev_create();
    lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(indev, ler_toque);

    montar_shell();

    xTaskCreate(tarefa_lvgl, "lvgl", 8192, NULL, 4, NULL);
}

void ui_iniciar(void) {
    trava = xSemaphoreCreateRecursiveMutex();
    ESP_ERROR_CHECK(trava ? ESP_OK : ESP_ERR_NO_MEM);

    i2c_iniciar();
    resetar_painel_e_toque();
    painel_iniciar();
    toque_iniciar();

    pintar(0x001F); /* azul sólido: prova que o painel subiu, antes do LVGL */
    exio_definir(EXIO2_LCD_BL, 1);

    lvgl_iniciar();
    xTaskCreate(tarefa_metricas, "metricas", 3072, NULL, 1, NULL);
    ESP_LOGI(TAG, "shell pronto");
}

void ui_registrar_sensor(const char *sensor_id, const char *area_id,
                         const char *unidade, int tem_min, double limite_min,
                         int tem_max, double limite_max) {
    ui_lock();
    /*
     * IDEMPOTENTE por sensor_id. A coleta re-regista a tabela inteira sempre
     * que a config muda, e sem esta busca cada nova versao acrescentava um
     * segundo tile para a MESMA entrada fisica — o ui_buscar_sensor devolve o
     * primeiro, portanto o duplicado nunca mais receberia leitura nenhuma e
     * ficava para sempre em "sem_leitura" ao lado do bom. Re-registar
     * ACTUALIZA area, unidade e limiares; nao zera o historico nem o tile.
     */
    ui_sensor_t *s = ui_buscar_sensor(sensor_id);
    if (!s && ui_n_sensores < UI_MAX_SENSORES) {
        s = &ui_sensores[ui_n_sensores++];
        memset(s, 0, sizeof *s);
        s->usado = true;
        snprintf(s->sensor_id, sizeof s->sensor_id, "%s", sensor_id);
        snprintf(s->status, sizeof s->status, "%s", "sem_leitura");
    }
    if (s) {
        snprintf(s->area_id, sizeof s->area_id, "%s", area_id ? area_id : "");
        snprintf(s->unidade, sizeof s->unidade, "%s", unidade ? unidade : "");
        s->tem_min = tem_min; s->limite_min = limite_min;
        s->tem_max = tem_max; s->limite_max = limite_max;
        ui_dashboard_marcar_sujo();
    }
    ui_unlock();
}

void ui_limpar_sensores(void) {
    ui_lock();
    /* O `tile` aponta para objectos LVGL que o ui_dashboard_reconstruir vai
     * deitar fora com um lv_obj_clean; zerar a lista aqui e marcar sujo deixa
     * essa reconstrucao acontecer na tarefa do LVGL, que e onde pode acontecer. */
    memset(ui_sensores, 0, sizeof ui_sensores);
    ui_n_sensores = 0;
    ui_dashboard_marcar_sujo();
    ui_unlock();
}

void ui_atualizar_leitura(const char *sensor_id, double valor, const char *unidade,
                          const char *status, int em_alarme,
                          int tem_min, double limite_min,
                          int tem_max, double limite_max) {
    ui_lock();
    ui_sensor_t *s = ui_buscar_sensor(sensor_id);
    if (s) {
        if (status && strcmp(status, "ok") == 0) {
            s->valor = valor;
            s->hist[s->proximo_hist] = (int32_t)lround(valor * 10.0);
            s->proximo_hist = (s->proximo_hist + 1) % UI_HIST;
            if (s->n_hist < UI_HIST) s->n_hist++;
            /* Aqui dentro, com o valor: e a idade DELE que o detalhe mostra.
             * Ca fora, o relogio reiniciava a cada tentativa falhada e o ecra
             * lia-se "atualizado ha 1 s" ao lado de "Dispositivo:
             * sensor_offline" — o numero no vidro era o ultimo bom, de ha
             * minutos, e a etiqueta jurava que era fresco. Uma leitura
             * descartada nao atualiza nada, portanto nao mexe no relogio. */
            s->atualizado_ms = ui_agora_ms();
        }
        if (unidade && *unidade) snprintf(s->unidade, sizeof s->unidade, "%s", unidade);
        snprintf(s->status, sizeof s->status, "%s", status ? status : "");
        s->em_alarme = em_alarme;
        s->tem_min = tem_min; s->limite_min = limite_min;
        s->tem_max = tem_max; s->limite_max = limite_max;
        ui_dashboard_refletir(s);
    }
    ui_unlock();
}

void ui_definir_densidade(int tiles_por_pagina) {
    ui_lock();
    ui_densidade = ui_calc_densidade_valida(tiles_por_pagina);
    ui_dashboard_marcar_sujo();
    ui_unlock();
}
