/* Partilhado entre os ui_*.c. O resto do firmware so conhece ui.h. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "lvgl.h"

#define UI_MAX_SENSORES 24
#define UI_HIST 60

#define UI_MAX_ALARMES 24
#define UI_ALT_CARTAO 64
#define UI_GAP_CARTAO 8

typedef struct {
    bool usado;
    char sensor_id[48];
    char area_id[48];
    char unidade[16];

    int tem_min, tem_max;
    double limite_min, limite_max;

    double valor;
    char status[24];
    int em_alarme;
    uint32_t atualizado_ms;

    /* valor x10 para caber no int32 do lv_chart sem perder a decima */
    int32_t hist[UI_HIST];
    size_t n_hist, proximo_hist;

    lv_obj_t *tile, *rot_valor, *rot_faixa, *rot_estado, *rot_id;
} ui_sensor_t;

extern ui_sensor_t ui_sensores[UI_MAX_SENSORES];
extern size_t ui_n_sensores;

void ui_lock(void);
void ui_unlock(void);
uint32_t ui_agora_ms(void);

/* Hora de parede como a UI a conhece: o que o ultimo ui_atualizar_status trouxe.
 * Devolvem sempre uma string valida ("--/--" / "--:--:--" antes da primeira). */
const char *ui_relogio_dia(void);
const char *ui_relogio_hora(void);

ui_sensor_t *ui_buscar_sensor(const char *sensor_id);
lv_obj_t *ui_camada_conteudo(void);

/* Marca actividade do dedo: congela carrossel e esteira (U8 do spec). */
void ui_marcar_toque(void);
int  ui_movimento_permitido(void);

void ui_dashboard_criar(lv_obj_t *pai);
void ui_dashboard_reconstruir(void);
/* Adia a reconstrucao para a tarefa do LVGL: uma rajada de registos custa uma
 * reconstrucao, nao uma por sensor. */
void ui_dashboard_marcar_sujo(void);
void ui_dashboard_aplicar_pendente(void);
void ui_dashboard_refletir(ui_sensor_t *s);
/* Salta para a pagina de um sensor e segura la (U7 do spec). Chamado pela
 * coluna de alarmes quando entra um alarme novo. */
void ui_dashboard_ir_para_sensor(const char *sensor_id);
/* A coluna chama isto ao entrar/sair: a grade passa de 784 para 624 px. So
 * reconstroi quando o estado muda, nunca a cada alarme. */
void ui_dashboard_ajustar_largura(int tem_alarme);
/* O rodape vive no ui.c; quem sabe em que pagina esta e o dashboard. */
void ui_mostrar_pagina(size_t atual, size_t total);

void ui_alarmes_criar(lv_obj_t *pai);
extern int ui_densidade;

/* Gaveta lateral esquerda (U6 do spec). Vive na tela, nao na camada de
 * conteudo, para sobreviver as reconstrucoes do dashboard. */
#define UI_LARG_GAVETA 260

void ui_gaveta_criar(lv_obj_t *tela);
void ui_gaveta_abrir(void);
void ui_gaveta_fechar(void);
/* O puxador e criado pelo shell (ui.c) porque a coluna de 16 px faz parte da
 * geometria da grade; quem lhe da comportamento e a gaveta. */
void ui_gaveta_ligar_puxador(lv_obj_t *puxador);
/* `tela` a NULL = destino ainda por ligar (abre nada, mas parece normal);
 * `futuro` = nao ha tela planeada, e o item mostra-se apagado. */
void ui_gaveta_registrar_destino(const char *nome, const char *sufixo,
                                 lv_obj_t *tela, int futuro);
void ui_mostrar_tela_cheia(lv_obj_t *tela);
/* Esconde a tela cheia que estiver em cima. O dashboard nunca foi escondido —
 * so estava tapado —, entao voltar e deixar de o tapar. */
void ui_voltar_ao_dashboard(void);

/* Devolve a tela criada, para o ui.c a registar como destino da gaveta. */
lv_obj_t *ui_diag_criar(lv_obj_t *tela);

/* Tela de configuracao/provisionamento (design §6). Protegida por PIN; so o PIN
 * persiste (NVS "coletor"/"pin_ui"). Mesmo contrato do ui_diag_criar. */
lv_obj_t *ui_config_criar(lv_obj_t *tela);

/* Tela de historico de alarmes. Uma linha por episodio, mais recente em cima.
 * Mesmo contrato do ui_diag_criar. */
lv_obj_t *ui_historico_criar(lv_obj_t *tela);

/* Detalhe de um sensor (design §6). Mesmo contrato de tela cheia do
 * ui_diag_criar, mas NAO e destino da gaveta: abre por toque num tile, e quem
 * abre entrega o sensor. Nao ha "o detalhe" em abstracto — o menu nao teria o
 * que la por. */
lv_obj_t *ui_detalhe_criar(lv_obj_t *tela);
void ui_detalhe_mostrar(ui_sensor_t *s);

/* Ritmo configuravel pelo Odoo (§7 do spec). Definidos no ui_dashboard.c, que e
 * quem os aplica; o ui.c le o ui_retoma_s no ui_movimento_permitido. */
extern unsigned ui_rotacao_s;
extern unsigned ui_retoma_s;
extern unsigned ui_esteira_px_s;
