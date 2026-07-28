/*
 * Tela de historico de alarmes (spec 2026-07-28-ui-historico-alarmes-design.md).
 *
 * Responde a pergunta que a esteira nao responde: este sensor ja disparou
 * antes, quanto tempo esteve fora, e alguem deu por isso. A esteira e o
 * presente; isto e a memoria.
 *
 * So MOSTRA o reconhecimento. Reconhecer no painel arrasta a questao de quem
 * assina, que o design poe no tier regulado.
 */
#include <stdio.h>
#include <string.h>

#include "ui.h"
#include "ui_calc.h" /* UI_LARGURA_PAINEL */
#include "ui_historico_dados.h"
#include "ui_interno.h"
#include "ui_tema.h"

#define COL_SENSOR 0
#define COL_LIMITE 1
#define COL_ENTRADA 2
#define COL_SAIDA 3
#define COL_DURACAO 4
#define COL_RECONH 5

#define TABELA_Y 50
#define TABELA_ALT 408

static lv_obj_t *tela_hist, *tabela_h, *rot_contagem, *sombra_h, *rot_vazio;

static void ao_tocar_voltar_h(lv_event_t *ev) {
    (void)ev;
    ui_voltar_ao_dashboard();
}

/* Mesma razao do ui_diag: a sombra diz que a lista continua, e apaga-se sozinha
 * ao fim porque o lv_obj_get_scroll_bottom ja desconta o scroll_y. */
static void atualizar_sombra_h(lv_event_t *ev) {
    (void)ev;
    if (!sombra_h || !tabela_h) return;
    lv_obj_update_layout(tabela_h);
    if (lv_obj_get_scroll_bottom(tabela_h) > 0) {
        lv_obj_remove_flag(sombra_h, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(sombra_h, LV_OBJ_FLAG_HIDDEN);
    }
}

/*
 * Reconstroi a tabela inteira. E barato (50 linhas de texto) e evita estado
 * incremental que se desalinha — a mesma escolha do dashboard.
 */
static void encher(void) {
    size_t n = ui_hist_guardados();
    unsigned long total = ui_hist_total();

    if (total > (unsigned long)n) {
        /* O anel encheu. Dizer quantos ficaram de fora e a diferenca entre uma
         * tela honesta e uma que mente por omissao. */
        lv_label_set_text_fmt(rot_contagem, "%u de %lu", (unsigned)n, total);
    } else {
        lv_label_set_text_fmt(rot_contagem, "%u", (unsigned)n);
    }

    if (n == 0) {
        lv_obj_add_flag(tabela_h, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(sombra_h, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(rot_vazio, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    lv_obj_remove_flag(tabela_h, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(rot_vazio, LV_OBJ_FLAG_HIDDEN);

    lv_table_set_row_count(tabela_h, (uint32_t)n + 1);
    uint32_t agora = ui_agora_ms();

    for (size_t i = 0; i < n; i++) {
        const ui_episodio_t *e = ui_hist_ver(i);
        uint32_t r = (uint32_t)i + 1;

        /* 230 px a montserrat_16 dao ~19 maiusculas. Cortar em 19 com
         * reticencias e melhor do que deixar o lv_table QUEBRAR A LINHA — que e
         * o que ele faz de facto, e nao truncar: um id comprido nao desaparecia,
         * duplicava a altura da linha e desalinhava a tabela toda. O campo
         * aceita 48 caracteres, portanto isto acontece de facto. */
        char id[24];
        if (strlen(e->sensor_id) > 19) {
            snprintf(id, sizeof id, "%.16s...", e->sensor_id);
        } else {
            snprintf(id, sizeof id, "%s", e->sensor_id);
        }
        lv_table_set_cell_value(tabela_h, r, COL_SENSOR, id);
        lv_table_set_cell_value(tabela_h, r, COL_LIMITE, e->limite);
        /* A data vai SEMPRE na entrada. O lv_table nao faz linhas que
         * atravessem colunas, portanto separadores de dia estao fora; e sem
         * data um episodio de ontem as 14:03 le-se igual a um de hoje. */
        lv_table_set_cell_value_fmt(tabela_h, r, COL_ENTRADA, "%s %.5s",
                                    e->dia_entrada, e->hora_entrada);
        /* HH:MM como na entrada, e nao os segundos crus do campo. Uma linha que
         * escreva "19:32" a entrada e "19:50:00" a saida contradiz-se a si
         * propria na mesma linha, e o segundo nao acrescenta nada a quem esta a
         * ler um historico. */
        if (e->hora_saida[0]) {
            lv_table_set_cell_value_fmt(tabela_h, r, COL_SAIDA, "%.5s", e->hora_saida);
        } else {
            lv_table_set_cell_value(tabela_h, r, COL_SAIDA, "em curso");
        }

        char dur[16];
        ui_hist_duracao(e, agora, dur, sizeof dur);
        lv_table_set_cell_value(tabela_h, r, COL_DURACAO, dur);

        if (e->hora_reconhecido[0]) {
            lv_table_set_cell_value_fmt(tabela_h, r, COL_RECONH, "%.5s",
                                        e->hora_reconhecido);
        } else {
            lv_table_set_cell_value(tabela_h, r, COL_RECONH, "--");
        }
    }
    atualizar_sombra_h(NULL);
}

/* Um segundo: e o passo da duracao dos episodios em curso. Com a tela
 * escondida nao ha nada a mostrar, e reconstruir 50 linhas por nada roubava
 * banda de PSRAM ao painel. */
static void ao_bater(lv_timer_t *t) {
    (void)t;
    if (!tela_hist || lv_obj_has_flag(tela_hist, LV_OBJ_FLAG_HIDDEN)) return;
    encher();
}

/* O ui_mostrar_tela_cheia manda LV_EVENT_REFRESH ao destapar. Sem isto, a tela
 * abria com o que tinha no arranque — anel vazio, ou seja "sem alarmes desde o
 * arranque" — e so o tick seguinte a corrigia. Um segundo inteiro a dizer que
 * nao ha alarmes com cinquenta ja guardados e pior do que nao ter optimizacao
 * nenhuma. */
static void ao_aparecer(lv_event_t *ev) {
    (void)ev;
    encher();
}

lv_obj_t *ui_historico_criar(lv_obj_t *pai) {
    tela_hist = lv_obj_create(pai);
    lv_obj_set_size(tela_hist, UI_LARGURA_PAINEL, 480);
    lv_obj_align(tela_hist, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_obj_set_style_bg_color(tela_hist, lv_color_hex(COR_FUNDO), 0);
    lv_obj_set_style_bg_opa(tela_hist, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(tela_hist, 0, 0);
    lv_obj_set_style_radius(tela_hist, 0, 0);
    lv_obj_set_style_pad_all(tela_hist, 0, 0);
    lv_obj_clear_flag(tela_hist, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(tela_hist, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t *voltar = lv_obj_create(tela_hist);
    lv_obj_set_size(voltar, 120, 34);
    lv_obj_align(voltar, LV_ALIGN_TOP_LEFT, 12, 6);
    ui_estilo_cartao(voltar);
    lv_obj_add_flag(voltar, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(voltar, ao_tocar_voltar_h, LV_EVENT_CLICKED, NULL);
    lv_obj_t *rv = ui_rotulo(voltar, LV_SYMBOL_LEFT " Voltar",
                             &lv_font_montserrat_16, COR_TEXTO);
    lv_obj_center(rv);

    lv_obj_t *tit = ui_rotulo(tela_hist, "ALARMES", &lv_font_montserrat_20,
                              COR_TEXTO_FRACO);
    lv_obj_align(tit, LV_ALIGN_TOP_LEFT, 148, 12);

    rot_contagem = ui_rotulo(tela_hist, "0", &lv_font_montserrat_20,
                             COR_TEXTO_FRACO);
    lv_obj_align(rot_contagem, LV_ALIGN_TOP_RIGHT, -12, 12);

    tabela_h = lv_table_create(tela_hist);
    lv_obj_set_size(tabela_h, 776, TABELA_ALT);
    lv_obj_align(tabela_h, LV_ALIGN_TOP_LEFT, 12, TABELA_Y);
    lv_obj_set_style_bg_color(tabela_h, lv_color_hex(COR_FUNDO), 0);
    lv_obj_set_style_border_color(tabela_h, lv_color_hex(COR_BORDA), 0);
    lv_obj_set_style_text_color(tabela_h, lv_color_hex(COR_TEXTO), LV_PART_ITEMS);
    /* montserrat_16 e nao o _20 do ui_diag, e a diferenca e o numero de colunas.
     * O diag tem quatro e sobra-lhe espaco; aqui sao seis, e a _20 mede ~13,2 px
     * por caractere — "Reconhecido" sozinho pedia 165 px e a soma dava 866 dos
     * 776 disponiveis. O lv_table nao trunca o que nao cabe: QUEBRA a linha,
     * portanto o excesso nao se via como texto cortado, via-se como cada celula
     * (cabecalho incluido) partida em duas e a tabela a mostrar seis episodios
     * em vez de dez. Baixar a fonte devolve as linhas e mantem os cabecalhos
     * escritos por extenso, que e o que diz ao tecnico o que cada coluna e. */
    lv_obj_set_style_text_font(tabela_h, &lv_font_montserrat_16, LV_PART_ITEMS);
    lv_obj_set_style_bg_color(tabela_h, lv_color_hex(COR_SUPERFICIE), LV_PART_ITEMS);
    lv_obj_set_style_border_color(tabela_h, lv_color_hex(COR_BORDA), LV_PART_ITEMS);
    lv_obj_set_style_pad_ver(tabela_h, 6, LV_PART_ITEMS);
    /* O ui_diag nao mexe nisto e nao precisa: com quatro colunas o pad do tema
     * (~18 px de cada lado) nao incomoda. Com seis colunas custa 216 px dos 776,
     * mais de um quarto da tabela gasto em ar, e era isso que empurrava metade
     * das celulas para a segunda linha. 6 px chegam para as colunas nao se
     * colarem umas as outras. */
    lv_obj_set_style_pad_hor(tabela_h, 6, LV_PART_ITEMS);

    lv_table_set_column_count(tabela_h, 6);
    lv_table_set_row_count(tabela_h, 1);
    /* 230 + 80 + 125 + 95 + 90 + 130 = 750 de 776, ja com os 12 px de pad por
     * celula. Medido no vidro e nao no papel: montserrat_16 da ~11 px por
     * maiuscula, ~9,5 por minuscula e ~9 por digito. Cada coluna leva a folga
     * de um caractere, senao a proxima palavra que ninguem previu volta a
     * partir a linha. A largura do reconhecimento e mandada pelo CABECALHO (11
     * caracteres), nao pelo conteudo (8); a do limite tambem (6 contra 3). */
    lv_table_set_column_width(tabela_h, COL_SENSOR, 230);
    lv_table_set_column_width(tabela_h, COL_LIMITE, 80);
    lv_table_set_column_width(tabela_h, COL_ENTRADA, 125);
    lv_table_set_column_width(tabela_h, COL_SAIDA, 95);
    lv_table_set_column_width(tabela_h, COL_DURACAO, 90);
    lv_table_set_column_width(tabela_h, COL_RECONH, 130);
    lv_table_set_cell_value(tabela_h, 0, COL_SENSOR, "Sensor");
    lv_table_set_cell_value(tabela_h, 0, COL_LIMITE, "Limite");
    lv_table_set_cell_value(tabela_h, 0, COL_ENTRADA, "Entrada");
    lv_table_set_cell_value(tabela_h, 0, COL_SAIDA, "Saida");
    lv_table_set_cell_value(tabela_h, 0, COL_DURACAO, "Duracao");
    lv_table_set_cell_value(tabela_h, 0, COL_RECONH, "Reconhecido");

    lv_obj_add_event_cb(tabela_h, atualizar_sombra_h, LV_EVENT_SCROLL, NULL);

    sombra_h = lv_obj_create(tela_hist);
    lv_obj_set_size(sombra_h, 774, 28);
    lv_obj_align_to(sombra_h, tabela_h, LV_ALIGN_OUT_BOTTOM_MID, 0, -29);
    lv_obj_remove_flag(sombra_h, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(sombra_h, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_border_width(sombra_h, 0, 0);
    lv_obj_set_style_radius(sombra_h, 0, 0);
    lv_obj_set_style_pad_all(sombra_h, 0, 0);
    lv_obj_set_style_bg_color(sombra_h, lv_color_hex(COR_FUNDO), 0);
    lv_obj_set_style_bg_grad_color(sombra_h, lv_color_hex(COR_FUNDO), 0);
    lv_obj_set_style_bg_grad_dir(sombra_h, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_main_opa(sombra_h, LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_grad_opa(sombra_h, LV_OPA_COVER, 0);
    lv_obj_add_flag(sombra_h, LV_OBJ_FLAG_HIDDEN);

    /* "desde o arranque" de proposito: e a verdade enquanto o arquivo do SD nao
     * existir (T8), e separa "nunca houve" de "nao me lembro". */
    rot_vazio = ui_rotulo(tela_hist, "sem alarmes desde o arranque",
                          &lv_font_montserrat_20, COR_TEXTO_FRACO);
    lv_obj_align(rot_vazio, LV_ALIGN_CENTER, 0, 0);

    lv_obj_add_event_cb(tela_hist, ao_aparecer, LV_EVENT_REFRESH, NULL);

    lv_timer_create(ao_bater, 1000, NULL);
    encher();
    return tela_hist;
}
