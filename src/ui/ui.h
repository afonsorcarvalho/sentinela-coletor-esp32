#pragma once

/*
 * API da UI do coletor. Todas as funcoes sao seguras de chamar de qualquer
 * tarefa: pegam o mutex do LVGL por dentro.
 *
 * Spec: docs/superpowers/specs/2026-07-28-ui-coletor-dashboard-design.md
 */

#include <stdint.h>

void ui_iniciar(void);

void ui_atualizar_status(int wifi_ok, int mqtt_ok, unsigned long sd_livre_kb,
                         const char *hora);
