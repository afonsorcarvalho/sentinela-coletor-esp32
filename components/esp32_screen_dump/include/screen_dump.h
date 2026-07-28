/*
 * Captura o framebuffer de um painel RGB do esp_lcd e envia-o em binario cru
 * pelo USB Serial/JTAG.
 *
 * LIMITE: so painel RGB paralelo. Paineis SPI/QSPI nao tem framebuffer
 * legivel do lado do ESP32 — esp_lcd_rgb_panel_get_frame_buffer nao existe
 * para eles.
 *
 * O componente nao conhece quem o usa: recebe o handle do painel e, se
 * houver, callbacks para congelar a UI durante a copia.
 *
 * AVISO: screen_dump_iniciar() instala um filtro global de log
 * (esp_log_set_vprintf). Durante a transmissao TODO o ESP_LOGx e descartado —
 * um unico byte de log no meio dos 768 000 bytes binarios desloca a imagem
 * inteira. Logs feitos com printf() directo NAO passam por ai: quem usa este
 * componente tem de os passar para ESP_LOGx. Ver README.
 */
#pragma once

#include "esp_err.h"
#include "esp_lcd_panel_ops.h"

typedef struct {
    esp_lcd_panel_handle_t painel;
    uint16_t largura;
    uint16_t altura;
    /* Opcionais. Sem eles a copia sai de um ecra que pode mudar a meio. */
    void (*travar)(void *ctx);
    void (*destravar)(void *ctx);
    void *ctx;
} screen_dump_cfg_t;

esp_err_t screen_dump_iniciar(const screen_dump_cfg_t *cfg);

/* Copia o framebuffer e transmite. Bloqueia ate acabar (~1 s a 800x480). */
esp_err_t screen_dump_capturar(void);

/* Tarefa que escuta "SNAP\n" no serial e chama screen_dump_capturar(). */
void screen_dump_servir(void);
