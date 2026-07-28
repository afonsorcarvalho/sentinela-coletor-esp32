#pragma once

/*
 * API da UI do coletor. Todas as funcoes sao seguras de chamar de qualquer
 * tarefa: pegam o mutex do LVGL por dentro.
 *
 * Spec: docs/superpowers/specs/2026-07-28-ui-coletor-dashboard-design.md
 */

#include <stdint.h>

#include "esp_lcd_panel_ops.h"

void ui_iniciar(void);

/* Para o componente de captura. Devolve NULL antes de ui_iniciar(). */
esp_lcd_panel_handle_t ui_painel(void);

/* Adaptadores para o screen_dump, que nao conhece o nosso mutex. */
void ui_travar_para_captura(void *ctx);
void ui_destravar_para_captura(void *ctx);

void ui_atualizar_status(int wifi_ok, int mqtt_ok, unsigned long sd_livre_kb,
                         const char *hora);

void ui_registrar_sensor(const char *sensor_id, const char *area_id,
                         const char *unidade, int tem_min, double limite_min,
                         int tem_max, double limite_max);

/* `status` e o status_leitura do contrato: "ok", "sensor_offline", ...
 * Diferente de "ok" pinta o tile de cinza e congela o ultimo valor. */
void ui_atualizar_leitura(const char *sensor_id, double valor, const char *unidade,
                          const char *status, int em_alarme,
                          int tem_min, double limite_min,
                          int tem_max, double limite_max);

void ui_definir_densidade(int tiles_por_pagina);

/* rotacao_s a 0 desliga o carrossel; esteira_px_s a 0 desliga a esteira. */
void ui_definir_ritmo(unsigned rotacao_s, unsigned retoma_s, unsigned esteira_px_s);

/* Alimentam a coluna de alarmes. Chamar mostrar repetidamente para o mesmo
 * sensor so actualiza o cartao; o salto do carrossel (U7) e a entrada da coluna
 * acontecem apenas na primeira vez. */
void ui_alarme_mostrar(const char *sensor_id, double valor,
                       const char *tipo_violacao, unsigned long segundos);
void ui_alarme_esconder(const char *sensor_id);

void ui_mock_iniciar(void);
