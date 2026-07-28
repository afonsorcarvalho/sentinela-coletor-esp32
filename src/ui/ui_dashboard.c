/*
 * Grade de sensores com densidade configuravel e paginacao derivada.
 *
 * Hierarquia deliberada: o valor domina, o sensor_id identifica, a faixa
 * contextualiza, e o estado so aparece quando e mau. Tile normal nao escreve
 * "OK" — ruido constante ensina o olho a ignorar, e depois o alarme tambem
 * passa despercebido.
 */
#include <stdio.h>
#include <string.h>

#include "ui.h"
#include "ui_calc.h"
#include "ui_interno.h"
#include "ui_tema.h"

int ui_densidade = 4;

static lv_obj_t *paginador;   /* lv_tileview: uma coluna por pagina */
static lv_obj_t *paginas[UI_MAX_SENSORES];
static size_t n_paginas;
static bool grade_suja;

static const lv_font_t *fonte_do_valor(int densidade) {
    switch (ui_calc_densidade_valida(densidade)) {
        case 1:  return &lv_font_montserrat_48;  /* 96 px chega na Task 10 */
        case 6:  return &lv_font_montserrat_40;
        case 12: return &lv_font_montserrat_28;
        default: return &lv_font_montserrat_48;
    }
}

static void ao_tocar_tile(lv_event_t *ev) {
    (void)ev; /* abre o detalhe na Task 9 */
}

static void criar_tile(ui_sensor_t *s, lv_obj_t *pagina, int larg, int alt) {
    s->tile = lv_obj_create(pagina);
    lv_obj_set_size(s->tile, larg, alt);
    ui_estilo_cartao(s->tile);
    lv_obj_add_flag(s->tile, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s->tile, ao_tocar_tile, LV_EVENT_CLICKED, s);

    lv_obj_t *id = ui_rotulo(s->tile, s->sensor_id, &lv_font_montserrat_16, COR_TEXTO_FRACO);
    lv_obj_align(id, LV_ALIGN_TOP_LEFT, 0, 0);

    s->rot_estado = ui_rotulo(s->tile, "", &lv_font_montserrat_16, COR_ALARME);
    lv_obj_align(s->rot_estado, LV_ALIGN_TOP_RIGHT, 0, 0);

    s->rot_valor = ui_rotulo(s->tile, "--", fonte_do_valor(ui_densidade), COR_TEXTO);
    lv_obj_align(s->rot_valor, LV_ALIGN_LEFT_MID, 0, 4);

    s->rot_faixa = ui_rotulo(s->tile, "", &lv_font_montserrat_16, COR_TEXTO_FRACO);
    lv_obj_align(s->rot_faixa, LV_ALIGN_BOTTOM_LEFT, 0, 0);
}

/* Registar N sensores reconstruindo a grade N vezes e O(N^2) em objectos LVGL,
 * e a rajada de boot (12 registos seguidos) segurava a CPU0 tempo bastante para
 * o interrupt watchdog disparar: o refill do bounce buffer do painel RGB e um
 * ISR que copia 16 KB da PSRAM por cada 10 linhas, e nao tem folga para
 * competir com a PSRAM a 40 MHz. Marcar sujo e reconstruir uma vez, ja na
 * tarefa do LVGL, torna a rajada O(N).
 * ponytail: flag simples em vez de fila de eventos — so ha um tipo de pendencia. */
void ui_dashboard_marcar_sujo(void) { grade_suja = true; }

void ui_dashboard_aplicar_pendente(void) {
    if (!grade_suja) return;
    grade_suja = false;
    ui_dashboard_reconstruir();
}

void ui_dashboard_criar(lv_obj_t *pai) {
    paginador = lv_tileview_create(pai);
    lv_obj_set_size(paginador, lv_pct(100), lv_pct(100));
    lv_obj_set_style_bg_opa(paginador, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(paginador, 0, 0);
    /* O tileview desenha uma barra de posicao por baixo das paginas — apanhada
     * na primeira captura de ecra, com 255 px, que e 784/3 e denunciou o que
     * era. Quem indica a pagina e o rodape; duas indicacoes a dizer o mesmo em
     * sitios diferentes so confundem. */
    lv_obj_set_scrollbar_mode(paginador, LV_SCROLLBAR_MODE_OFF);
    ui_dashboard_reconstruir();
}

/* Chamada quando muda a densidade ou entra/sai um sensor. Refaz a grade toda:
 * e barato (dezenas de objectos) e evita estado incremental que se desalinha. */
void ui_dashboard_reconstruir(void) {
    if (!paginador) return;
    lv_obj_clean(paginador);
    for (size_t i = 0; i < UI_MAX_SENSORES; i++) ui_sensores[i].tile = NULL;

    int d = ui_calc_densidade_valida(ui_densidade);
    int colunas, linhas;
    ui_calc_grade(d, &colunas, &linhas);

    /* A largura da grade nao depende ainda da coluna de alarmes (Task 5). */
    int larg_area = ui_calc_largura_grade(0);
    const int gap = 8;
    int larg = (larg_area - gap * (colunas + 1)) / colunas;
    int alt = (ALTURA_CONTEUDO - gap * (linhas + 1)) / linhas;

    n_paginas = ui_calc_paginas(ui_n_sensores, d);

    for (size_t p = 0; p < n_paginas; p++) {
        paginas[p] = lv_tileview_add_tile(paginador, (uint8_t)p, 0, LV_DIR_HOR);
        lv_obj_set_style_pad_all(paginas[p], gap, 0);
        lv_obj_set_style_pad_gap(paginas[p], gap, 0);
        lv_obj_set_flex_flow(paginas[p], LV_FLEX_FLOW_ROW_WRAP);
        lv_obj_clear_flag(paginas[p], LV_OBJ_FLAG_SCROLLABLE);
    }

    if (ui_n_sensores == 0) {
        lv_obj_t *aviso = ui_rotulo(paginas[0],
            "Sem sensores na configuracao\nAguardando config do Odoo",
            &lv_font_montserrat_20, COR_TEXTO_FRACO);
        lv_obj_set_style_text_align(aviso, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_center(aviso);
        return;
    }

    for (size_t i = 0; i < ui_n_sensores; i++) {
        size_t p = ui_calc_pagina_do_indice(i, d);
        criar_tile(&ui_sensores[i], paginas[p], larg, alt);
        ui_dashboard_refletir(&ui_sensores[i]);
    }
}

/* Limite ausente escreve travessao, como a linha de alarme do contrato faz. */
static void formatar_faixa(const ui_sensor_t *s, char *saida, size_t max) {
    char lo[24] = "--", hi[24] = "--";
    if (s->tem_min) snprintf(lo, sizeof lo, "%.1f", s->limite_min);
    if (s->tem_max) snprintf(hi, sizeof hi, "%.1f", s->limite_max);
    snprintf(saida, max, "%s ... %s %s", lo, hi, s->unidade);
}

void ui_dashboard_refletir(ui_sensor_t *s) {
    if (!s->tile) return;

    int offline = strcmp(s->status, "ok") != 0;

    char faixa[64];
    formatar_faixa(s, faixa, sizeof faixa);
    lv_label_set_text(s->rot_faixa, faixa);

    /* NAO usar lv_label_set_text_fmt com %f: o lv_snprintf e uma implementacao
     * propria do LVGL que compila o suporte a virgula flutuante fora quando
     * LV_USE_FLOAT esta a 0, que e o default. O especificador e engolido e sobra
     * o "f" literal no ecra — foi exactamente o que apareceu no painel. A faixa
     * aqui ao lado sempre funcionou por usar a snprintf da libc, e essa
     * diferenca foi o que denunciou a causa. */
    if (s->n_hist == 0) {
        lv_label_set_text(s->rot_valor, "--");
    } else {
        char valor[24];
        snprintf(valor, sizeof valor, "%.1f", s->valor);
        lv_label_set_text(s->rot_valor, valor);
    }

    uint32_t cor_valor = COR_TEXTO, cor_fundo = COR_SUPERFICIE, cor_borda = COR_BORDA;
    const char *estado = "";

    if (offline) {
        /* Cinza, mantendo o ultimo valor: e informacao, o travessao nao e. */
        cor_valor = COR_OFFLINE;
        cor_borda = COR_OFFLINE;
        estado = s->status;
    } else if (s->em_alarme) {
        cor_valor = COR_ALARME;
        cor_fundo = COR_ALARME_FUNDO;
        cor_borda = COR_ALARME;
        /* Texto alem da cor: quem nao distingue vermelho le o motivo. */
        estado = (s->tem_min && s->valor < s->limite_min) ? "ABAIXO" : "ACIMA";
    }

    lv_obj_set_style_text_color(s->rot_valor, lv_color_hex(cor_valor), 0);
    lv_obj_set_style_bg_color(s->tile, lv_color_hex(cor_fundo), 0);
    lv_obj_set_style_border_color(s->tile, lv_color_hex(cor_borda), 0);
    lv_obj_set_style_border_width(s->tile, (offline || s->em_alarme) ? 2 : 1, 0);
    lv_label_set_text(s->rot_estado, estado);
    lv_obj_set_style_text_color(s->rot_estado,
                                lv_color_hex(offline ? COR_OFFLINE : COR_ALARME), 0);
}
