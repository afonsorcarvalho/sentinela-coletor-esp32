/*
 * Coluna de alarmes: existe apenas enquanto ha alarme nao reconhecido (U3).
 *
 * A mudanca de layout e deliberada e e SINAL — so acontece quando algo
 * aconteceu, e o movimento periferico chama o olho de quem passa. Por isso a
 * coluna nao esta la sempre a ocupar 20% da largura por uma lista que, num
 * sistema saudavel, esta vazia quase sempre.
 */
#include <stdio.h>
#include <string.h>

#include "aviso/padrao.h"
#include "ui.h"
#include "ui_calc.h"
#include "ui_historico_dados.h"
#include "ui_interno.h"
#include "ui_tema.h"

#define COR_COLUNA 0x20161A
#define PASSO_CARTAO (UI_ALT_CARTAO + UI_GAP_CARTAO)
#define PAD_COLUNA 6
/* Faixa do topo da coluna, de cima para baixo: titulo (a fonte 16 tem
 * line_height 18, a partir de y=0), depois o botao de silenciar. A janela
 * comeca abaixo dos dois — se comecasse abaixo so do titulo, como comecava
 * antes de haver botao, os primeiros 36 px de cartao ficavam por baixo dele. */
#define Y_BOTAO 22
#define ALT_BOTAO 30
#define Y_JANELA (Y_BOTAO + ALT_BOTAO + 6)
#define ALT_JANELA (ALTURA_CONTEUDO - 2 * PAD_COLUNA - Y_JANELA)
#define ALT_VEU 20

/* Quantos cartoes cabem na janela sem cortar. Com este ou menos, a esteira
 * fica parada — movimento sem motivo distrai (§5.2 do spec). */
#define CABEM (ALT_JANELA / PASSO_CARTAO)

typedef struct {
    char sensor_id[48];
    char violacao[24];
    double valor;
    uint32_t desde_ms;
} alarme_t;

static alarme_t alarmes[UI_MAX_ALARMES];
static size_t n_alarmes;

static lv_obj_t *coluna, *janela, *fita, *rot_titulo, *veus[2];
static lv_obj_t *botao_silenciar, *rot_silenciar;

/* Reconstruir a fita a cada leitura seria uma rajada de objectos LVGL vinda da
 * tarefa do mock/leitor — a mesma forma que ja disparou o interrupt watchdog
 * nesta placa (armadilha 11). Marca-se sujo e reconstroi-se uma vez, dentro da
 * batida da esteira, que ja corre na tarefa do LVGL e com o lock tomado. */
static bool fita_suja;

static int deslocamento;        /* px; negativo = a fita subiu */
static int resto_milipx;        /* fraccao de px por gastar entre batidas */
static uint32_t ultima_batida_ms;

/* ------------------------------------------------------------- desenho --- */

static void ao_tocar_cartao(lv_event_t *ev) {
    (void)ev; /* o modal e o reconhecimento ficam para depois — §8 do spec */
}

static void criar_cartao(lv_obj_t *pai, const alarme_t *a) {
    lv_obj_t *c = lv_obj_create(pai);
    lv_obj_set_size(c, lv_pct(100), UI_ALT_CARTAO);
    ui_estilo_cartao(c);
    lv_obj_set_style_bg_color(c, lv_color_hex(COR_ALARME_FUNDO), 0);
    lv_obj_set_style_border_color(c, lv_color_hex(COR_ALARME), 0);
    lv_obj_set_style_border_side(c, LV_BORDER_SIDE_LEFT, 0);
    lv_obj_set_style_border_width(c, 3, 0);
    lv_obj_set_style_radius(c, 4, 0);
    /* 18 + 22 + 18 das tres linhas = 58, e 64 - 2*3 de pad = 58. Nao ha folga
     * para arredondar: pad vertical maior faz a ultima linha sair do cartao. */
    lv_obj_set_style_pad_ver(c, 3, 0);
    lv_obj_set_style_pad_hor(c, 7, 0);
    lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(c, ao_tocar_cartao, LV_EVENT_CLICKED, NULL);

    lv_obj_t *id = ui_rotulo(c, a->sensor_id, &lv_font_montserrat_16, COR_ALARME);
    lv_obj_align(id, LV_ALIGN_TOP_LEFT, 0, 0);

    /* Nada de lv_label_set_text_fmt com %f: o lv_snprintf nao traz virgula
     * flutuante (armadilha 7). */
    char linha[64];
    snprintf(linha, sizeof linha, "%.1f", a->valor);
    lv_obj_t *v = ui_rotulo(c, linha, &lv_font_montserrat_20, COR_TEXTO);
    lv_obj_align(v, LV_ALIGN_LEFT_MID, 0, 0);

    unsigned min = (ui_agora_ms() - a->desde_ms) / 60000U;
    snprintf(linha, sizeof linha, "%s - %u min", a->violacao, min);
    lv_obj_t *d = ui_rotulo(c, linha, &lv_font_montserrat_16, COR_TEXTO_FRACO);
    lv_obj_align(d, LV_ALIGN_BOTTOM_LEFT, 0, 0);
}

/* Corre na tarefa do LVGL, do callback do toque — que e exactamente a tarefa
 * que o contrato do aviso/padrao.h reserva ao aviso_silenciar. Sem trava, de
 * proposito: e o modulo que ordena as escritas para que uma leitura apanhada a
 * meio atrase a tecla um tick em vez de a perder. */
static void ao_tocar_silenciar(lv_event_t *ev) {
    (void)ev;
    aviso_silenciar(ui_agora_ms());
}

/*
 * Com falha de sistema activa o botao diz-se impotente em vez de fingir: o
 * alarme de sistema nao se cala, e um botao que parece calar e nao cala destroi
 * a confianca em todos os outros botoes do painel.
 *
 * "(sens.)" e nao "(sensores)" porque o rotulo tem de caber nos 134 px uteis do
 * botao: a montserrat 16 mede "Silenciar (sensores)" a 155,6 px, e um lv_label
 * sem largura fixa nao quebra a linha — cresce e fica cortado nas duas pontas
 * pelo pai, que e o pior dos dois fracassos.
 */
static void atualizar_rotulo_silenciar(void) {
    if (!rot_silenciar) return;
    lv_label_set_text(rot_silenciar,
                      aviso_sistema_activo() ? "Silenciar (sens.)" : "Silenciar");
}

static void reconstruir_fita(void) {
    lv_obj_clean(fita);
    /* Duas copias quando a lista nao cabe: com uma so, a fita acaba por sair
     * toda pelo topo e a janela fica a esvaziar-se ate ao salto de volta.
     * Segunda copia + laco no passo exacto de uma copia = laco sem costura.
     * ponytail: 2x objectos, no maximo 48 cartoes — barato ao pe de manter
     * uma fila circular de objectos reciclados. */
    int transborda = (int)n_alarmes > CABEM;
    for (int c = 0; c < (transborda ? 2 : 1); c++) {
        for (size_t i = 0; i < n_alarmes; i++) criar_cartao(fita, &alarmes[i]);
    }

    /* O gradiente anuncia o que esta fora da vista. Quando tudo cabe nao ha
     * nada fora da vista, e o veu so serviria para apagar o topo do unico
     * cartao — foi o que se viu na primeira captura. */
    for (int i = 0; i < 2; i++) {
        if (transborda) {
            lv_obj_clear_flag(veus[i], LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(veus[i], LV_OBJ_FLAG_HIDDEN);
        }
    }

    lv_label_set_text_fmt(rot_titulo, "ALARMES  [%d]", (int)n_alarmes);
    atualizar_rotulo_silenciar();

    int ciclo = (int)n_alarmes * PASSO_CARTAO;
    if (ciclo == 0 || deslocamento <= -ciclo) deslocamento = 0;
    lv_obj_set_y(fita, deslocamento);
}

/* ------------------------------------------------------------- esteira --- */

static void ao_bater_esteira(lv_timer_t *t) {
    (void)t;

    uint32_t agora = ui_agora_ms();
    uint32_t dt = agora - ultima_batida_ms;
    ultima_batida_ms = agora;
    if (dt > 200) dt = 200; /* voltar de congelado nao pode dar um salto */

    if (fita_suja) {
        fita_suja = false;
        reconstruir_fita();
    }

    if ((int)n_alarmes <= CABEM || ui_esteira_px_s == 0) {
        if (deslocamento != 0) {
            deslocamento = 0;
            lv_obj_set_y(fita, 0);
        }
        return;
    }
    if (!ui_movimento_permitido()) return; /* dedo na tela congela tudo (U8) */

    /* Acumular em milesimos de px: com esteira_px_s baixo, um passo inteiro por
     * batida seria rapido demais e um passo truncado a zero nunca andava. */
    resto_milipx += (int)(ui_esteira_px_s * dt);
    int passo = resto_milipx / 1000;
    if (passo == 0) return;
    resto_milipx -= passo * 1000;

    deslocamento -= passo;
    if (deslocamento <= -(int)n_alarmes * PASSO_CARTAO) {
        deslocamento += (int)n_alarmes * PASSO_CARTAO;
    }
    lv_obj_set_y(fita, deslocamento);
}

/* --------------------------------------------------------------- monta --- */

/* Gradiente sobre a janela a dizer que a lista continua fora da vista. Sem
 * isto, 5 de 12 parecem 12 de 12 e alguem conclui que tratou de tudo. */
static lv_obj_t *criar_veu(lv_obj_t *pai, int em_cima) {
    lv_obj_t *g = lv_obj_create(pai);
    lv_obj_set_size(g, lv_pct(100), ALT_VEU);
    lv_obj_align(g, em_cima ? LV_ALIGN_TOP_MID : LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_set_style_border_width(g, 0, 0);
    lv_obj_set_style_radius(g, 0, 0);
    lv_obj_set_style_pad_all(g, 0, 0);
    lv_obj_clear_flag(g, LV_OBJ_FLAG_CLICKABLE); /* nao rouba o toque ao cartao */
    lv_obj_clear_flag(g, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(g, lv_color_hex(COR_COLUNA), 0);
    lv_obj_set_style_bg_grad_color(g, lv_color_hex(COR_COLUNA), 0);
    lv_obj_set_style_bg_grad_dir(g, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_main_opa(g, em_cima ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_grad_opa(g, em_cima ? LV_OPA_TRANSP : LV_OPA_COVER, 0);
    lv_obj_add_flag(g, LV_OBJ_FLAG_HIDDEN);
    return g;
}

void ui_alarmes_criar(lv_obj_t *pai) {
    coluna = lv_obj_create(pai);
    lv_obj_set_size(coluna, UI_LARGURA_COL_ALARMES, ALTURA_CONTEUDO);
    lv_obj_align(coluna, LV_ALIGN_TOP_RIGHT, 0, 0);
    ui_estilo_cartao(coluna);
    lv_obj_set_style_radius(coluna, 0, 0);
    lv_obj_set_style_bg_color(coluna, lv_color_hex(COR_COLUNA), 0);
    lv_obj_set_style_border_color(coluna, lv_color_hex(COR_ALARME), 0);
    lv_obj_set_style_border_side(coluna, LV_BORDER_SIDE_LEFT, 0);
    lv_obj_set_style_pad_all(coluna, PAD_COLUNA, 0);

    rot_titulo = ui_rotulo(coluna, "ALARMES  [0]", &lv_font_montserrat_16, COR_ALARME);
    lv_obj_align(rot_titulo, LV_ALIGN_TOP_LEFT, 0, 0);

    botao_silenciar = lv_obj_create(coluna);
    lv_obj_set_size(botao_silenciar, UI_LARGURA_COL_ALARMES - 8, ALT_BOTAO);
    lv_obj_align(botao_silenciar, LV_ALIGN_TOP_LEFT, 0, Y_BOTAO);
    ui_estilo_cartao(botao_silenciar);
    lv_obj_add_flag(botao_silenciar, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(botao_silenciar, ao_tocar_silenciar, LV_EVENT_CLICKED, NULL);
    rot_silenciar = ui_rotulo(botao_silenciar, "Silenciar",
                              &lv_font_montserrat_16, COR_TEXTO);
    lv_obj_center(rot_silenciar);

    janela = lv_obj_create(coluna);
    lv_obj_set_size(janela, lv_pct(100), ALT_JANELA);
    lv_obj_align(janela, LV_ALIGN_TOP_LEFT, 0, Y_JANELA);
    lv_obj_set_style_bg_opa(janela, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(janela, 0, 0);
    lv_obj_set_style_pad_all(janela, 0, 0);
    lv_obj_clear_flag(janela, LV_OBJ_FLAG_SCROLLABLE);
    /* A janela e a mascara: o que a fita tem a mais fica cortado por ela. */

    fita = lv_obj_create(janela);
    lv_obj_set_width(fita, lv_pct(100));
    lv_obj_set_height(fita, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(fita, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(fita, 0, 0);
    lv_obj_set_style_pad_all(fita, 0, 0);
    lv_obj_set_style_pad_gap(fita, UI_GAP_CARTAO, 0);
    lv_obj_set_flex_flow(fita, LV_FLEX_FLOW_COLUMN);
    lv_obj_clear_flag(fita, LV_OBJ_FLAG_SCROLLABLE);

    /* Depois da fita: irmaos criados a seguir desenham por cima. */
    veus[0] = criar_veu(janela, 1);
    veus[1] = criar_veu(janela, 0);

    /* ~30 Hz, que e o que o painel a 39 Hz consegue mostrar. A velocidade vem
     * do ui_esteira_px_s, nao do periodo. */
    lv_timer_create(ao_bater_esteira, 33, NULL);
    lv_obj_add_flag(coluna, LV_OBJ_FLAG_HIDDEN);
}

/* ------------------------------------------------------------- entradas --- */

static void atualizar_visibilidade(void) {
    int tem = n_alarmes > 0;
    if (tem) {
        lv_obj_clear_flag(coluna, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(coluna, LV_OBJ_FLAG_HIDDEN);
    }
    ui_dashboard_ajustar_largura(tem);
}

void ui_alarme_mostrar(const char *sensor_id, double valor,
                       const char *tipo_violacao, unsigned long segundos) {
    ui_lock();
    alarme_t *a = NULL;
    for (size_t i = 0; i < n_alarmes; i++) {
        if (strcmp(alarmes[i].sensor_id, sensor_id) == 0) { a = &alarmes[i]; break; }
    }
    /* `segundos` diz ha quanto tempo o alarme JA dura — depois de um reboot com
     * o alarme activo nao vem zero. A esteira ja o usa para o seu relogio; o
     * historico tem de partir do mesmo instante, senao o cartao diz "20 min" e a
     * linha do historico diz "< 1 min" para o mesmo alarme. Era exactamente a
     * discordancia que a decisao D4 do spec existe para impedir. */
    uint32_t desde_ms = ui_agora_ms() - (uint32_t)(segundos * 1000UL);

    /* O episodio abre-se AQUI e nao no chamador: este `if (!a)` e a borda de
     * subida. A esteira e o historico leem o mesmo sinal no mesmo instante,
     * portanto nao podem discordar.
     *
     * E fica FORA do teste de capacidade de proposito. A esteira so mostra 24
     * cartoes; o anel guarda 50. Com a esteira cheia, o bloco de baixo nao corre
     * e o 25.o alarme nunca chegaria ao historico — um furo silencioso, e logo
     * na altura em que ha mais alarmes do que alguem consegue ver. */
    if (!a) {
        ui_hist_abrir(sensor_id, tipo_violacao, ui_relogio_dia(),
                      ui_relogio_hora(), desde_ms);
    }

    if (!a && n_alarmes < UI_MAX_ALARMES) {
        /* Mais recente entra em cima: o alarme novo e o que ninguem viu. */
        for (size_t i = n_alarmes; i > 0; i--) alarmes[i] = alarmes[i - 1];
        a = &alarmes[0];
        n_alarmes++;
        memset(a, 0, sizeof *a);
        snprintf(a->sensor_id, sizeof a->sensor_id, "%s", sensor_id);
        a->desde_ms = desde_ms;
        /* U7: o alarme manda no carrossel. Sem isto o sensor que interessa
         * podia ficar invisivel ate 96 s. */
        ui_dashboard_ir_para_sensor(sensor_id);
        atualizar_visibilidade();
    }
    if (a) {
        a->valor = valor;
        snprintf(a->violacao, sizeof a->violacao, "%s", tipo_violacao ? tipo_violacao : "");
        fita_suja = true;
    }
    ui_unlock();
}

void ui_alarme_esconder(const char *sensor_id) {
    ui_lock();
    /* Borda de descida, pela mesma razao — e FORA do laco pelo simetrico da
     * razao que poe o abrir fora do teste de capacidade. Com a esteira cheia, o
     * alarme extra abre episodio mas nunca entra em `alarmes[]`, portanto este
     * laco nunca o encontra: fechado aqui dentro, o episodio ficava aberto para
     * sempre, a mostrar uma duracao a crescer, e a guarda de idempotencia do
     * ui_hist_abrir bloqueava todos os episodios seguintes daquele sensor. Isso
     * e pior do que nao registar nada. O ui_hist_fechar e no-op sem episodio
     * aberto, e o custo aqui e um varrimento de <=50 ids curtos por chamada.
     * ponytail: varrimento linear; so pesaria se o anel crescesse muito. */
    ui_hist_fechar(sensor_id, ui_relogio_hora(), ui_agora_ms());
    for (size_t i = 0; i < n_alarmes; i++) {
        if (strcmp(alarmes[i].sensor_id, sensor_id) == 0) {
            for (size_t j = i; j + 1 < n_alarmes; j++) alarmes[j] = alarmes[j + 1];
            n_alarmes--;
            fita_suja = true;
            atualizar_visibilidade();
            break;
        }
    }
    ui_unlock();
}

void ui_historico_reconhecer(const char *sensor_id) {
    ui_lock();
    ui_hist_reconhecer(sensor_id, ui_relogio_hora());
    ui_unlock();
}
