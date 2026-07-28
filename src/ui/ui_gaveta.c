/*
 * Gaveta lateral esquerda (U6 do spec).
 *
 * Fica na esquerda de proposito: a coluna de alarmes vive na direita, e assim o
 * gesto de abrir o menu nunca disputa o mesmo pixel com o toque num cartao de
 * alarme. Adivinhar mal num painel de alarmes e caro.
 *
 * O puxador e visivel e responde a TOQUE, nao so a arrasto — gesto invisivel
 * ninguem descobre, e um tecnico que nunca viu o painel tem de conseguir chegar
 * ao diagnostico.
 *
 * Mora na tela, nao na camada de conteudo: o dashboard reconstroi-se a cada
 * mudanca de densidade e a cada entrada/saida da coluna de alarmes, e uma
 * gaveta pendurada la dentro desaparecia no meio de um lv_obj_clean.
 */
#include <stdio.h>
#include <string.h>

#include "ui_calc.h"
#include "ui_interno.h"
#include "ui_tema.h"

#define MAX_DESTINOS 6
#define ALT_PAINEL (ALTURA_BARRA + ALTURA_CONTEUDO + ALTURA_RODAPE)
#define ALT_ITEM 44

/* Duas coisas diferentes, e junta-las num unico "ativo" apaga a distincao que o
 * spec pede: `tela` a NULL e temporario (a tela ainda nao foi escrita, Tasks 7 e
 * 8), `futuro` e permanente (nao ha tela planeada para ja). So o segundo se ve —
 * o item apagado anuncia o que vem sem prometer que abre. */
typedef struct {
    char nome[24];
    char sufixo[16];
    lv_obj_t *tela;
    int futuro;
} destino_t;

static destino_t destinos[MAX_DESTINOS];
static size_t n_destinos;

static lv_obj_t *veu, *painel_gaveta, *lista, *puxador;
static lv_obj_t *tela_cheia_atual;
static bool aberta;

/* ------------------------------------------------------------- abre/fecha --- */

void ui_gaveta_fechar(void) {
    lv_obj_add_flag(veu, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(painel_gaveta, LV_OBJ_FLAG_HIDDEN);
    aberta = false;
}

void ui_gaveta_abrir(void) {
    lv_obj_clear_flag(veu, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(painel_gaveta, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(veu);
    lv_obj_move_foreground(painel_gaveta);
    /* O puxador sobe por cima do painel: continua visivel com a gaveta aberta e
     * continua a ser o alvo que a fecha (§6 do spec). Ancorado a x=0 e com 260
     * px, o painel tapava-o, e a promessa de "toque no puxador fecha" morria. */
    if (puxador) lv_obj_move_foreground(puxador);
    aberta = true;
}

void ui_mostrar_tela_cheia(lv_obj_t *tela) {
    ui_gaveta_fechar();
    if (tela_cheia_atual) lv_obj_add_flag(tela_cheia_atual, LV_OBJ_FLAG_HIDDEN);
    tela_cheia_atual = tela;
    lv_obj_clear_flag(tela, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(tela);
    /* Avisar a tela de que acabou de aparecer. Quem so se redesenha quando esta
     * visivel — para nao gastar banda de PSRAM a pintar o que ninguem ve — fica
     * senao a mostrar o que tinha no arranque ate ao proximo tick: o historico
     * abria com "sem alarmes desde o arranque" durante um segundo inteiro, com
     * cinquenta episodios ja guardados. Aqui, e nao em cada tela, porque todas
     * passam por esta funcao e a proxima teria o mesmo problema.
     * Quem nao precisa ignora o evento. */
    lv_obj_send_event(tela, LV_EVENT_REFRESH, NULL);
}

/* O dashboard nunca foi escondido, so tapado: destapar chega. Nao se toca no
 * carrossel nem na esteira — eles continuaram a correr por tras da tela cheia, e
 * mexer-lhes aqui era uma tela a alterar o estado de outra. O congelamento de
 * ui_retoma_s segundos que se ve a seguir vem do toque no botao, como qualquer
 * outro toque, e nao daqui. */
void ui_voltar_ao_dashboard(void) {
    if (!tela_cheia_atual) return;
    lv_obj_add_flag(tela_cheia_atual, LV_OBJ_FLAG_HIDDEN);
    tela_cheia_atual = NULL;
}

/* --------------------------------------------------------------- gestos --- */

static void ao_tocar_veu(lv_event_t *ev) { (void)ev; ui_gaveta_fechar(); }

static void ao_tocar_puxador(lv_event_t *ev) {
    (void)ev;
    if (aberta) ui_gaveta_fechar(); else ui_gaveta_abrir();
}

/* Arrasto: da esquerda para a direita abre, de volta fecha. O toque e que e a
 * porta descoberta por quem nunca viu o painel; o arrasto e para quem ja sabe. */
static void ao_arrastar(lv_event_t *ev) {
    lv_dir_t dir = lv_indev_get_gesture_dir(lv_event_get_indev(ev));
    if (dir == LV_DIR_RIGHT) ui_gaveta_abrir();
    else if (dir == LV_DIR_LEFT) ui_gaveta_fechar();
}

static void ao_tocar_destino(lv_event_t *ev) {
    destino_t *d = lv_event_get_user_data(ev);
    if (d->tela) ui_mostrar_tela_cheia(d->tela);
}

void ui_gaveta_ligar_puxador(lv_obj_t *p) {
    puxador = p;
    lv_obj_add_flag(p, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(p, ao_tocar_puxador, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(p, ao_arrastar, LV_EVENT_GESTURE, NULL);
}

/* ---------------------------------------------------------------- monta --- */

void ui_gaveta_criar(lv_obj_t *tela) {
    veu = lv_obj_create(tela);
    lv_obj_set_size(veu, UI_LARGURA_PAINEL, ALT_PAINEL);
    lv_obj_align(veu, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_obj_set_style_bg_color(veu, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(veu, LV_OPA_50, 0);
    lv_obj_set_style_border_width(veu, 0, 0);
    lv_obj_set_style_radius(veu, 0, 0);
    lv_obj_set_style_pad_all(veu, 0, 0);
    lv_obj_clear_flag(veu, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(veu, ao_tocar_veu, LV_EVENT_CLICKED, NULL);
    lv_obj_add_flag(veu, LV_OBJ_FLAG_HIDDEN);

    painel_gaveta = lv_obj_create(tela);
    lv_obj_set_size(painel_gaveta, UI_LARG_GAVETA, ALT_PAINEL);
    lv_obj_align(painel_gaveta, LV_ALIGN_TOP_LEFT, 0, 0);
    ui_estilo_cartao(painel_gaveta);
    lv_obj_set_style_radius(painel_gaveta, 0, 0);
    lv_obj_set_style_border_side(painel_gaveta, LV_BORDER_SIDE_RIGHT, 0);
    lv_obj_set_style_pad_all(painel_gaveta, 12, 0);
    lv_obj_add_event_cb(painel_gaveta, ao_arrastar, LV_EVENT_GESTURE, NULL);
    lv_obj_add_flag(painel_gaveta, LV_OBJ_FLAG_HIDDEN);

    /* Pad esquerdo maior do que os 12 do painel: os 16 px do puxador ficam por
     * cima, e um item que comecasse debaixo dele parecia cortado. */
    lv_obj_t *tit = ui_rotulo(painel_gaveta, "MENU", &lv_font_montserrat_16,
                              COR_TEXTO_FRACO);
    lv_obj_align(tit, LV_ALIGN_TOP_LEFT, UI_LARGURA_PUXADOR, 0);

    lista = lv_obj_create(painel_gaveta);
    lv_obj_set_size(lista, UI_LARG_GAVETA - 24 - UI_LARGURA_PUXADOR, 320);
    lv_obj_align(lista, LV_ALIGN_TOP_LEFT, UI_LARGURA_PUXADOR, 30);
    lv_obj_set_style_bg_opa(lista, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(lista, 0, 0);
    lv_obj_set_style_pad_all(lista, 0, 0);
    lv_obj_set_style_pad_gap(lista, 8, 0);
    lv_obj_set_flex_flow(lista, LV_FLEX_FLOW_COLUMN);
    lv_obj_clear_flag(lista, LV_OBJ_FLAG_SCROLLABLE);

    /* Identificadores do coletor: e o que o tecnico procura primeiro e nao tem
     * casa em mais tela nenhuma. Fixos por agora — a versao de config so passa a
     * ter valor real quando a config retida do Odoo existir. */
    lv_obj_t *rod = ui_rotulo(painel_gaveta,
        "COL-TEST-01\nfw 0.1.0 - cfg v0\ntoque fora para fechar",
        &lv_font_montserrat_16, COR_TEXTO_FRACO);
    lv_obj_align(rod, LV_ALIGN_BOTTOM_LEFT, UI_LARGURA_PUXADOR, 0);
}

void ui_gaveta_registrar_destino(const char *nome, const char *sufixo,
                                 lv_obj_t *tela_destino, int futuro) {
    if (n_destinos >= MAX_DESTINOS) return;
    destino_t *d = &destinos[n_destinos++];
    snprintf(d->nome, sizeof d->nome, "%s", nome);
    snprintf(d->sufixo, sizeof d->sufixo, "%s", sufixo ? sufixo : "");
    d->tela = tela_destino;
    d->futuro = futuro;

    lv_obj_t *item = lv_obj_create(lista);
    lv_obj_set_size(item, lv_pct(100), ALT_ITEM);
    ui_estilo_cartao(item);
    lv_obj_set_style_bg_color(item, lv_color_hex(0x242833), 0);
    lv_obj_set_style_pad_hor(item, 10, 0);
    if (futuro) {
        /* O spec pede "tracejado". O LVGL 9 nao tem borda tracejada — o dash so
         * existe para lv_line — e desenhar quatro linhas por item para simular
         * seria muito codigo por pouca informacao. Fica apagado: sem
         * preenchimento, borda e texto no cinzento de offline. Anuncia o que vem
         * sem prometer que abre, que e o que o tracejado la fazia.
         * ponytail: se em campo nao ler como "inactivo", ai sim vale a pena o
         * desenho customizado. */
        lv_obj_set_style_bg_opa(item, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_color(item, lv_color_hex(COR_OFFLINE), 0);
        lv_obj_set_style_opa(item, LV_OPA_60, 0);
    }
    lv_obj_add_event_cb(item, ao_tocar_destino, LV_EVENT_CLICKED, d);

    lv_obj_t *n = ui_rotulo(item, d->nome, &lv_font_montserrat_20,
                            futuro ? COR_OFFLINE : COR_TEXTO);
    lv_obj_align(n, LV_ALIGN_LEFT_MID, 0, 0);
    if (*d->sufixo) {
        lv_obj_t *s = ui_rotulo(item, d->sufixo, &lv_font_montserrat_16,
                                COR_TEXTO_FRACO);
        lv_obj_align(s, LV_ALIGN_RIGHT_MID, 0, 0);
    }
}
