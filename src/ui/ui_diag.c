/*
 * Tela de diagnostico (design §6): ferramenta de instalacao e de campo.
 *
 * Responde a uma pergunta so — "porque e que isto nao esta a funcionar?" — e
 * responde-a no sitio onde o tecnico esta, de pe a frente do painel, sem laptop
 * e sem serial. Por isso a tabela do barramento vem primeiro: quando um sensor
 * falta no dashboard, a duvida e sempre se o endereco responde.
 *
 * Tela cheia opaca, escondida por omissao, mostrada pela gaveta. Cobre tudo,
 * incluindo o puxador — enquanto esta em cima, a unica saida e o "< Voltar", e
 * e por isso que ele tem de funcionar.
 */
#include <stdio.h>

#include "ui.h"
#include "ui_calc.h"
#include "ui_interno.h"
#include "ui_tema.h"

#define MAX_ENDERECOS 8

#define COL_ENDERECO 0
#define COL_ESTADO 1
#define COL_CRC 2
#define COL_LATENCIA 3

/* Sombra do que esta na tabela. O lv_table guarda texto, e o texto nao diz se a
 * linha deve ficar vermelha; o callback de desenho precisa do estado cru. */
typedef struct {
    uint8_t endereco;
    int respondendo;
    unsigned erros_crc;
} linha_t;

static linha_t linhas[MAX_ENDERECOS];
static size_t n_linhas;

static lv_obj_t *tela_diag, *tabela;
static lv_obj_t *rot_wifi_d, *rot_mqtt_d, *rot_sd_d, *rot_selado, *rot_cfg,
    *rot_fonte_hora;

/* ------------------------------------------------------------------ cor --- */

/*
 * O LVGL 9 nao tem estilo por celula no lv_table — o unico gancho e este, que
 * apanha cada tarefa de desenho ja com a linha/coluna em base.id1/id2 e deixa
 * trocar a cor antes de pintar. Alternativa era uma grade de labels a mao; a
 * tabela paga-se pelo alinhamento das colunas, que e o que se le de relance.
 *
 * O amarelo do CRC ganha ao vermelho da linha muda de proposito: um endereco
 * morto COM erros de CRC acumulados nao e o mesmo caso que um endereco morto e
 * limpo (cabo solto vs. ruido no barramento), e apagar essa diferenca perde a
 * unica pista que separa os dois.
 */
static void ao_desenhar_celula(lv_event_t *ev) {
    lv_draw_task_t *t = lv_event_get_draw_task(ev);
    lv_draw_label_dsc_t *d = lv_draw_task_get_label_dsc(t);
    if (!d) return; /* a moldura da celula, nao o texto */
    if (d->base.id1 == 0 || d->base.id1 > n_linhas) return; /* cabecalho */

    const linha_t *l = &linhas[d->base.id1 - 1];
    if (d->base.id2 == COL_CRC && l->erros_crc > 0) {
        d->color = lv_color_hex(COR_ATENCAO);
    } else if (!l->respondendo) {
        d->color = lv_color_hex(COR_ALARME);
    }
}

/* ----------------------------------------------------------------- API --- */

void ui_diag_atualizar(uint8_t endereco, int respondendo, unsigned erros_crc,
                       unsigned latencia_ms) {
    ui_lock();
    if (tabela) {
        size_t i = 0;
        while (i < n_linhas && linhas[i].endereco != endereco) i++;
        if (i == n_linhas && n_linhas < MAX_ENDERECOS) {
            n_linhas++;
            lv_table_set_row_count(tabela, n_linhas + 1);
        }
        if (i < n_linhas) {
            linhas[i].endereco = endereco;
            linhas[i].respondendo = respondendo;
            linhas[i].erros_crc = erros_crc;

            uint32_t r = (uint32_t)i + 1;
            lv_table_set_cell_value_fmt(tabela, r, COL_ENDERECO, "%u", endereco);
            lv_table_set_cell_value(tabela, r, COL_ESTADO,
                                    respondendo ? "responde" : "sem resposta");
            lv_table_set_cell_value_fmt(tabela, r, COL_CRC, "%u", erros_crc);
            /* Latencia de quem nao responde e zero por falta de resposta, nao
             * por ser rapido — "0 ms" ao lado de "sem resposta" era mentira. */
            if (respondendo) {
                lv_table_set_cell_value_fmt(tabela, r, COL_LATENCIA, "%u ms",
                                            latencia_ms);
            } else {
                lv_table_set_cell_value(tabela, r, COL_LATENCIA, "-");
            }
        }
    }
    ui_unlock();
}

/* O estado do MQTT distingue "sem rede" de "auth recusada" — requisito
 * explicito do design §5.2. O segundo e erro de cadastro no Odoo, o primeiro e
 * erro de campo, e confundi-los manda o tecnico para o lado errado. Por isso o
 * motivo e escrito por extenso, nunca reduzido a "erro". */
static void pintar_mqtt(int ok, const char *motivo) {
    if (ok) {
        lv_label_set_text(rot_mqtt_d, "MQTT: conectado");
        lv_obj_set_style_text_color(rot_mqtt_d, lv_color_hex(COR_OK), 0);
    } else {
        lv_label_set_text_fmt(rot_mqtt_d, "MQTT: %s",
                              motivo && *motivo ? motivo : "desconhecido");
        lv_obj_set_style_text_color(rot_mqtt_d, lv_color_hex(COR_ALARME), 0);
    }
}

void ui_diag_atualizar_rede(const char *ssid, int rssi, int mqtt_ok,
                            const char *motivo_mqtt, unsigned long sd_livre_kb,
                            const char *ultimo_selado, int config_versao,
                            const char *fonte_hora) {
    ui_lock();
    if (rot_wifi_d) {
        lv_label_set_text_fmt(rot_wifi_d, "WiFi: %s   %d dBm",
                              ssid && *ssid ? ssid : "(sem SSID)", rssi);
        lv_obj_set_style_text_color(
            rot_wifi_d, lv_color_hex(ssid && *ssid ? COR_TEXTO : COR_OFFLINE), 0);
        pintar_mqtt(mqtt_ok, motivo_mqtt);
        lv_label_set_text_fmt(rot_sd_d, "SD livre: %lu MB", sd_livre_kb / 1024UL);
        lv_label_set_text_fmt(rot_selado, "Ultimo selado: %s",
                              ultimo_selado && *ultimo_selado ? ultimo_selado
                                                              : "(nenhum)");
        lv_label_set_text_fmt(rot_cfg, "config_version: %d", config_versao);
        lv_label_set_text_fmt(rot_fonte_hora, "Fonte da hora: %s",
                              fonte_hora && *fonte_hora ? fonte_hora : "--");
    }
    ui_unlock();
}

/* --------------------------------------------------------------- monta --- */

static void ao_tocar_voltar(lv_event_t *ev) {
    (void)ev;
    ui_voltar_ao_dashboard();
}

static lv_obj_t *linha_rede(lv_obj_t *pai, const char *texto) {
    lv_obj_t *r = ui_rotulo(pai, texto, &lv_font_montserrat_20, COR_TEXTO);
    lv_obj_set_width(r, lv_pct(100));
    return r;
}

lv_obj_t *ui_diag_criar(lv_obj_t *pai) {
    tela_diag = lv_obj_create(pai);
    lv_obj_set_size(tela_diag, UI_LARGURA_PAINEL, 480);
    lv_obj_align(tela_diag, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_obj_set_style_bg_color(tela_diag, lv_color_hex(COR_FUNDO), 0);
    lv_obj_set_style_bg_opa(tela_diag, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(tela_diag, 0, 0);
    lv_obj_set_style_radius(tela_diag, 0, 0);
    lv_obj_set_style_pad_all(tela_diag, 0, 0);
    lv_obj_clear_flag(tela_diag, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(tela_diag, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t *voltar = lv_obj_create(tela_diag);
    lv_obj_set_size(voltar, 120, 34);
    lv_obj_align(voltar, LV_ALIGN_TOP_LEFT, 12, 6);
    ui_estilo_cartao(voltar);
    lv_obj_add_flag(voltar, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(voltar, ao_tocar_voltar, LV_EVENT_CLICKED, NULL);
    lv_obj_t *rv = ui_rotulo(voltar, LV_SYMBOL_LEFT " Voltar",
                             &lv_font_montserrat_16, COR_TEXTO);
    lv_obj_center(rv);

    lv_obj_t *tit = ui_rotulo(tela_diag, "DIAGNOSTICO", &lv_font_montserrat_20,
                              COR_TEXTO_FRACO);
    lv_obj_align(tit, LV_ALIGN_TOP_LEFT, 148, 12);

    tabela = lv_table_create(tela_diag);
    lv_obj_set_size(tabela, 776, 176);
    lv_obj_align(tabela, LV_ALIGN_TOP_LEFT, 12, 50);
    lv_obj_set_style_bg_color(tabela, lv_color_hex(COR_FUNDO), 0);
    lv_obj_set_style_border_color(tabela, lv_color_hex(COR_BORDA), 0);
    lv_obj_set_style_text_color(tabela, lv_color_hex(COR_TEXTO), LV_PART_ITEMS);
    lv_obj_set_style_text_font(tabela, &lv_font_montserrat_20, LV_PART_ITEMS);
    lv_obj_set_style_bg_color(tabela, lv_color_hex(COR_SUPERFICIE), LV_PART_ITEMS);
    lv_obj_set_style_border_color(tabela, lv_color_hex(COR_BORDA), LV_PART_ITEMS);
    lv_obj_set_style_pad_ver(tabela, 6, LV_PART_ITEMS);

    lv_table_set_column_count(tabela, 4);
    lv_table_set_row_count(tabela, 1);
    lv_table_set_column_width(tabela, COL_ENDERECO, 150);
    lv_table_set_column_width(tabela, COL_ESTADO, 210);
    lv_table_set_column_width(tabela, COL_CRC, 190);
    lv_table_set_column_width(tabela, COL_LATENCIA, 180);
    lv_table_set_cell_value(tabela, 0, COL_ENDERECO, "Endereco");
    lv_table_set_cell_value(tabela, 0, COL_ESTADO, "Estado");
    lv_table_set_cell_value(tabela, 0, COL_CRC, "Erros CRC");
    lv_table_set_cell_value(tabela, 0, COL_LATENCIA, "Latencia");

    lv_obj_add_flag(tabela, LV_OBJ_FLAG_SEND_DRAW_TASK_EVENTS);
    lv_obj_add_event_cb(tabela, ao_desenhar_celula, LV_EVENT_DRAW_TASK_ADDED, NULL);

    lv_obj_t *bloco = lv_obj_create(tela_diag);
    lv_obj_set_size(bloco, 776, 234);
    lv_obj_align(bloco, LV_ALIGN_TOP_LEFT, 12, 234);
    ui_estilo_cartao(bloco);
    lv_obj_set_style_pad_all(bloco, 12, 0);
    lv_obj_set_style_pad_gap(bloco, 6, 0);
    lv_obj_set_flex_flow(bloco, LV_FLEX_FLOW_COLUMN);

    rot_wifi_d = linha_rede(bloco, "WiFi: --");
    rot_mqtt_d = linha_rede(bloco, "MQTT: --");
    rot_sd_d = linha_rede(bloco, "SD livre: --");
    rot_selado = linha_rede(bloco, "Ultimo selado: --");
    rot_cfg = linha_rede(bloco, "config_version: --");
    rot_fonte_hora = linha_rede(bloco, "Fonte da hora: --");

    return tela_diag;
}
