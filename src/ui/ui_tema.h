/*
 * Tema visual do coletor — escuro industrial.
 *
 * Porquê escuro: o painel vive em corredor ou sala técnica, muitas vezes com
 * pouca luz, e é olhado de passagem. Fundo escuro reflete menos, cansa menos
 * a olhar de relance, e faz o vermelho de alarme saltar — num fundo branco o
 * mesmo vermelho compete com o resto da tela.
 *
 * Regra que o resto do código tem de respeitar: estado NUNCA é comunicado só
 * por cor. Todo tile em alarme também muda a borda e escreve o motivo. Cerca
 * de 8% dos homens têm alguma deficiência de visão de cores, e um técnico de
 * manutenção não é exceção estatística.
 */
#ifndef UI_TEMA_H
#define UI_TEMA_H

#include "lvgl.h"

#define COR_FUNDO 0x16181D    /* fundo da aplicação */
#define COR_SUPERFICIE 0x1E222B /* tile, cartão, linha de tabela */
#define COR_BORDA 0x2A2E37
#define COR_TEXTO 0xE8EAED
#define COR_TEXTO_FRACO 0x9AA0AA

#define COR_OK 0x34D399
#define COR_ATENCAO 0xFBBF24
#define COR_ALARME 0xF87171
#define COR_ALARME_FUNDO 0x3B1D22 /* fundo do tile em alarme: escuro, não berrante */
#define COR_OFFLINE 0x6B7280

#define ALTURA_BARRA 44
#define ALTURA_RODAPE 36
#define ALTURA_CONTEUDO (480 - ALTURA_BARRA - ALTURA_RODAPE)

/* Aplica o fundo/borda padrão de cartão e remove o scroll que o LVGL põe
 * por default em qualquer lv_obj. */
static inline void ui_estilo_cartao(lv_obj_t *obj) {
    lv_obj_set_style_bg_color(obj, lv_color_hex(COR_SUPERFICIE), 0);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(obj, lv_color_hex(COR_BORDA), 0);
    lv_obj_set_style_border_width(obj, 1, 0);
    lv_obj_set_style_radius(obj, 6, 0);
    lv_obj_set_style_pad_all(obj, 8, 0);
    lv_obj_clear_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
}

static inline lv_obj_t *ui_rotulo(lv_obj_t *pai, const char *texto,
                                  const lv_font_t *fonte, uint32_t cor) {
    lv_obj_t *r = lv_label_create(pai);
    lv_label_set_text(r, texto);
    lv_obj_set_style_text_font(r, fonte, 0);
    lv_obj_set_style_text_color(r, lv_color_hex(cor), 0);
    return r;
}

#endif /* UI_TEMA_H */
