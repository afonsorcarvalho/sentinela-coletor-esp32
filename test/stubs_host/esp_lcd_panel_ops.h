#ifndef STUB_HOST_ESP_LCD_PANEL_OPS_H
#define STUB_HOST_ESP_LCD_PANEL_OPS_H

/* So por causa do `ui/ui.h`, que o coleta.c inclui e que declara o
 * ui_painel(). Nenhum teste de host toca no painel; o que falta e o tipo. */
typedef void *esp_lcd_panel_handle_t;

#endif
