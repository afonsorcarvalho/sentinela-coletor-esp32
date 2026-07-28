/*
 * Detalhe de um sensor (design §6): "este valor esta a subir ou ja estava
 * assim?" — a unica pergunta que o tile nao responde.
 *
 * Abre por TOQUE NUM TILE, nao pela gaveta: e a unica tela cheia que nao e um
 * destino do menu, porque nao existe "o detalhe" em abstracto, existe o detalhe
 * de um sensor. Quem a abre entrega o sensor; ela nao o procura por nome.
 *
 * Tela cheia opaca escondida por omissao, com o mesmo "< Voltar" das outras.
 *
 * O grafico obedece a uma hierarquia: a linha de dados e a grossa e clara, as
 * de limite sao finas, apagadas e ESCRITAS ("min -20.0", "max -15.0") na goteira
 * a esquerda. Um limite que so se distinguisse por ser vermelho nao existia para
 * quem nao distingue vermelho — e a regra do ui_tema.h vale aqui como no tile.
 */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "ui_calc.h"
#include "ui_interno.h"
#include "ui_tema.h"

/* Geometria em coordenadas absolutas da tela. E deliberado: as linhas de limite
 * sao irmas do grafico, nao filhas, e so acertam com ele se as duas contas
 * usarem a mesma origem. */
#define CARTAO_Y 48
#define CARTAO_H 86

#define GOTEIRA_X 12
#define GOTEIRA_L 86 /* cabe "max -15.0" a font 16 */

#define GRAF_X 104
#define GRAF_Y 164
#define GRAF_W 684
#define GRAF_H 300

static lv_obj_t *tela_detalhe, *grafico;
static lv_chart_series_t *serie;
static lv_obj_t *rot_id, *rot_area, *rot_valor, *rot_unidade, *rot_estado,
    *rot_idade, *rot_modbus;
static lv_obj_t *linha_min, *linha_max, *rot_min, *rot_max;

/* Quem esta a ser mostrado. Aponta para dentro do ui_sensores, que nao se move —
 * a grade reconstroi-se por baixo (a coluna de alarmes entra e sai enquanto esta
 * tela esta aberta) e destroi os tiles, mas nao o array. */
static ui_sensor_t *sensor;

/* ------------------------------------------------------------- grafico --- */

/*
 * O buffer e circular e guarda o valor x10. Ler pela ordem do indice dava uma
 * descontinuidade no meio da curva — invisivel num sinal de ruido, obvia numa
 * onda. A ordem cronologica comeca no mais antigo, que e onde a proxima escrita
 * vai cair quando o buffer esta cheio.
 *
 * Com menos de UI_HIST amostras, os pontos vao para a DIREITA e a esquerda fica
 * vazia (LV_CHART_POINT_NONE). Encostar a esquerda esticava o eixo do tempo a
 * medida que o historico enchia, e uma curva que muda de escala sozinha nao se
 * pode comparar com a de ha um minuto.
 *
 * Devolve o intervalo do eixo Y em lo/hi (ja em decimos), para as linhas de
 * limite se colocarem com a MESMA escala que o grafico usou.
 */
static void encher_grafico(const ui_sensor_t *s, int32_t *lo, int32_t *hi) {
    int32_t *p = lv_chart_get_series_y_array(grafico, serie);
    for (size_t i = 0; i < UI_HIST; i++) p[i] = LV_CHART_POINT_NONE;

    size_t n = s->n_hist > UI_HIST ? UI_HIST : s->n_hist;
    size_t inicio = (s->proximo_hist + UI_HIST - n) % UI_HIST;

    int32_t menor = INT32_MAX, maior = INT32_MIN;
    for (size_t i = 0; i < n; i++) {
        int32_t v = s->hist[(inicio + i) % UI_HIST];
        p[UI_HIST - n + i] = v;
        if (v < menor) menor = v;
        if (v > maior) maior = v;
    }

    /* O eixo inclui sempre os limites, mesmo que os dados nunca la cheguem:
     * senao um sensor estavel ocupava a altura toda e parecia estar no limite.
     * E inclui sempre os dados, mesmo fora da faixa — em alarme, a excursao e
     * exactamente o que ha para ver. */
    if (s->tem_min) {
        int32_t m = (int32_t)lround(s->limite_min * 10.0);
        if (m < menor) menor = m;
        if (m > maior) maior = m;
    }
    if (s->tem_max) {
        int32_t m = (int32_t)lround(s->limite_max * 10.0);
        if (m < menor) menor = m;
        if (m > maior) maior = m;
    }
    if (menor > maior) { menor = 0; maior = 100; } /* sem dados e sem limites */

    /* Folga para as linhas de limite nao ficarem coladas a moldura: uma linha em
     * cima da borda le-se como borda. Minimo de 0.5 para o caso degenerado de
     * min == max. */
    int32_t margem = (maior - menor) / 8;
    if (margem < 5) margem = 5;
    *lo = menor - margem;
    *hi = maior + margem;

    lv_chart_set_axis_range(grafico, LV_CHART_AXIS_PRIMARY_Y, *lo, *hi);
    lv_chart_refresh(grafico);
}

/* Mesma conta que o lv_chart faz em value_to_y(): lv_map para a altura do
 * conteudo e depois inverte. O grafico tem pad e borda a zero de proposito, para
 * a area de conteudo ser o rectangulo todo e esta conta nao precisar de os
 * descontar. */
static void por_limite(lv_obj_t *linha, lv_obj_t *rot, int tem, double limite,
                       const char *prefixo, int32_t lo, int32_t hi) {
    if (!tem || hi <= lo) {
        lv_obj_add_flag(linha, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(rot, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    lv_obj_clear_flag(linha, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(rot, LV_OBJ_FLAG_HIDDEN);

    int32_t v = (int32_t)lround(limite * 10.0);
    int y = GRAF_Y + GRAF_H - (int)(((int64_t)(v - lo) * GRAF_H) / (hi - lo));
    lv_obj_set_pos(linha, GRAF_X, y);

    /* snprintf da libc, nao lv_label_set_text_fmt: o lv_snprintf compila o
     * suporte a virgula flutuante fora e o "%.1f" saia como "f" (armadilha 7). */
    char t[32];
    snprintf(t, sizeof t, "%s %.1f", prefixo, limite);
    lv_label_set_text(rot, t);
    lv_obj_set_pos(rot, GOTEIRA_X, y - 9); /* meia altura da font 16 */
}

/* ------------------------------------------------------------- repinta --- */

static void repintar(void) {
    const ui_sensor_t *s = sensor;
    if (!s) return;

    lv_label_set_text(rot_id, s->sensor_id);
    lv_label_set_text(rot_area, s->area_id);

    char t[32];
    if (s->n_hist == 0) {
        lv_label_set_text(rot_valor, "--");
    } else {
        snprintf(t, sizeof t, "%.1f", s->valor);
        lv_label_set_text(rot_valor, t);
    }
    lv_label_set_text(rot_unidade, s->unidade);

    int offline = strcmp(s->status, "ok") != 0;
    uint32_t cor = COR_TEXTO;
    const char *estado = "";
    if (offline) {
        cor = COR_OFFLINE;
    } else if (s->em_alarme) {
        cor = COR_ALARME;
        /* Texto alem da cor, como no tile. */
        estado = (s->tem_min && s->valor < s->limite_min) ? "ABAIXO DO MINIMO"
                                                          : "ACIMA DO MAXIMO";
    }
    lv_obj_set_style_text_color(rot_valor, lv_color_hex(cor), 0);
    lv_label_set_text(rot_estado, estado);

    /* Realinhar depois do texto: a largura do valor muda com o sinal e com a
     * casa decimal, e um alinhamento fixo deixava buracos ou sobreposicoes. */
    lv_obj_align_to(rot_unidade, rot_valor, LV_ALIGN_OUT_RIGHT_BOTTOM, 8, -8);
    lv_obj_align_to(rot_estado, rot_unidade, LV_ALIGN_OUT_RIGHT_BOTTOM, 16, 0);

    /* "Ha quanto tempo" e mais util do que a hora da leitura: a pergunta em pe a
     * frente do painel e se o numero ainda esta vivo, nao quando nasceu. */
    if (s->atualizado_ms == 0) {
        lv_label_set_text(rot_idade, "sem leitura");
    } else {
        uint32_t seg = (ui_agora_ms() - s->atualizado_ms) / 1000U;
        if (seg < 60) {
            lv_label_set_text_fmt(rot_idade, "atualizado ha %u s", (unsigned)seg);
        } else {
            lv_label_set_text_fmt(rot_idade, "atualizado ha %u min",
                                  (unsigned)(seg / 60U));
        }
    }

    /* Estado do dispositivo que serve o canal. O endereco Modbus ainda nao vive
     * no ui_sensor_t (chega com a T9 do plano do firmware); ate la o que ha e o
     * status_leitura do contrato, que ja distingue o canal vivo do mudo. */
    lv_label_set_text_fmt(rot_modbus, "Dispositivo: %s",
                          offline ? s->status : "responde");
    lv_obj_set_style_text_color(rot_modbus,
                                lv_color_hex(offline ? COR_ALARME : COR_OK), 0);

    int32_t lo, hi;
    encher_grafico(s, &lo, &hi);
    por_limite(linha_min, rot_min, s->tem_min, s->limite_min, "min", lo, hi);
    por_limite(linha_max, rot_max, s->tem_max, s->limite_max, "max", lo, hi);
}

/* Um timer so, e so enquanto a tela esta a vista. A curva tem de avancar sem
 * toque nenhum, e a idade da leitura tem de contar mesmo quando nao chega
 * leitura nova — as duas coisas pedem uma batida, nao um evento. */
static void ao_bater(lv_timer_t *t) {
    (void)t;
    if (!tela_detalhe || lv_obj_has_flag(tela_detalhe, LV_OBJ_FLAG_HIDDEN)) return;
    repintar();
}

void ui_detalhe_mostrar(ui_sensor_t *s) {
    if (!tela_detalhe || !s) return;
    sensor = s;
    repintar();
    ui_mostrar_tela_cheia(tela_detalhe);
}

/* --------------------------------------------------------------- monta --- */

static void ao_tocar_voltar(lv_event_t *ev) {
    (void)ev;
    ui_voltar_ao_dashboard();
}

static lv_obj_t *criar_rot_goteira(lv_obj_t *pai) {
    lv_obj_t *r = ui_rotulo(pai, "", &lv_font_montserrat_16, COR_TEXTO_FRACO);
    lv_obj_set_width(r, GOTEIRA_L);
    lv_obj_set_style_text_align(r, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_add_flag(r, LV_OBJ_FLAG_HIDDEN);
    return r;
}

static lv_obj_t *criar_linha_limite(lv_obj_t *pai) {
    lv_obj_t *l = lv_obj_create(pai);
    lv_obj_set_size(l, GRAF_W, 1);
    lv_obj_set_style_bg_color(l, lv_color_hex(COR_TEXTO_FRACO), 0);
    lv_obj_set_style_bg_opa(l, LV_OPA_60, 0); /* contexto, nao dados */
    lv_obj_set_style_border_width(l, 0, 0);
    lv_obj_set_style_radius(l, 0, 0);
    lv_obj_set_style_pad_all(l, 0, 0);
    lv_obj_clear_flag(l, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(l, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(l, LV_OBJ_FLAG_HIDDEN);
    return l;
}

lv_obj_t *ui_detalhe_criar(lv_obj_t *pai) {
    tela_detalhe = lv_obj_create(pai);
    lv_obj_set_size(tela_detalhe, UI_LARGURA_PAINEL, 480);
    lv_obj_align(tela_detalhe, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_obj_set_style_bg_color(tela_detalhe, lv_color_hex(COR_FUNDO), 0);
    lv_obj_set_style_bg_opa(tela_detalhe, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(tela_detalhe, 0, 0);
    lv_obj_set_style_radius(tela_detalhe, 0, 0);
    lv_obj_set_style_pad_all(tela_detalhe, 0, 0);
    lv_obj_clear_flag(tela_detalhe, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(tela_detalhe, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t *voltar = lv_obj_create(tela_detalhe);
    lv_obj_set_size(voltar, 120, 34);
    lv_obj_align(voltar, LV_ALIGN_TOP_LEFT, 12, 6);
    ui_estilo_cartao(voltar);
    lv_obj_add_flag(voltar, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(voltar, ao_tocar_voltar, LV_EVENT_CLICKED, NULL);
    lv_obj_t *rv = ui_rotulo(voltar, LV_SYMBOL_LEFT " Voltar",
                             &lv_font_montserrat_16, COR_TEXTO);
    lv_obj_center(rv);

    /* O sensor_id E o titulo: nao ha "o detalhe", ha o detalhe do CAM-03. */
    rot_id = ui_rotulo(tela_detalhe, "--", &lv_font_montserrat_28, COR_TEXTO);
    lv_obj_align(rot_id, LV_ALIGN_TOP_LEFT, 148, 6);
    rot_area = ui_rotulo(tela_detalhe, "", &lv_font_montserrat_20, COR_TEXTO_FRACO);
    lv_obj_align(rot_area, LV_ALIGN_TOP_RIGHT, -12, 14);

    lv_obj_t *cartao = lv_obj_create(tela_detalhe);
    lv_obj_set_size(cartao, 776, CARTAO_H);
    lv_obj_align(cartao, LV_ALIGN_TOP_LEFT, 12, CARTAO_Y);
    ui_estilo_cartao(cartao);
    lv_obj_set_style_pad_all(cartao, 10, 0);

    rot_valor = ui_rotulo(cartao, "--", &lv_font_montserrat_48, COR_TEXTO);
    lv_obj_align(rot_valor, LV_ALIGN_LEFT_MID, 0, 0);
    rot_unidade = ui_rotulo(cartao, "", &lv_font_montserrat_20, COR_TEXTO_FRACO);
    rot_estado = ui_rotulo(cartao, "", &lv_font_montserrat_20, COR_ALARME);

    rot_idade = ui_rotulo(cartao, "--", &lv_font_montserrat_20, COR_TEXTO_FRACO);
    lv_obj_align(rot_idade, LV_ALIGN_TOP_RIGHT, 0, 0);
    rot_modbus = ui_rotulo(cartao, "Dispositivo: --", &lv_font_montserrat_20,
                           COR_TEXTO_FRACO);
    lv_obj_align(rot_modbus, LV_ALIGN_BOTTOM_RIGHT, 0, 0);

    /* Sem legenda: ha uma serie so e o titulo ja diz qual. O que falta dizer e o
     * eixo do tempo, que nao tem marcas — e para isso que chega "agora >". */
    lv_obj_t *cap = ui_rotulo(tela_detalhe, "ULTIMAS 60 LEITURAS",
                              &lv_font_montserrat_16, COR_TEXTO_FRACO);
    lv_obj_align(cap, LV_ALIGN_TOP_LEFT, GRAF_X, 140);
    lv_obj_t *agora = ui_rotulo(tela_detalhe, "agora >", &lv_font_montserrat_16,
                                COR_TEXTO_FRACO);
    lv_obj_align(agora, LV_ALIGN_TOP_RIGHT, -12, 140);

    grafico = lv_chart_create(tela_detalhe);
    lv_obj_set_size(grafico, GRAF_W, GRAF_H);
    lv_obj_set_pos(grafico, GRAF_X, GRAF_Y);
    lv_chart_set_type(grafico, LV_CHART_TYPE_LINE);
    lv_chart_set_point_count(grafico, UI_HIST);
    /* Pad e borda a zero: a area de conteudo passa a ser o rectangulo todo, e as
     * linhas de limite acertam com a curva sem descontar molduras. */
    lv_obj_set_style_pad_all(grafico, 0, 0);
    lv_obj_set_style_border_width(grafico, 0, 0);
    lv_obj_set_style_radius(grafico, 4, 0);
    lv_obj_set_style_bg_color(grafico, lv_color_hex(COR_SUPERFICIE), 0);
    lv_obj_set_style_bg_opa(grafico, LV_OPA_COVER, 0);
    lv_obj_clear_flag(grafico, LV_OBJ_FLAG_SCROLLABLE);
    /* Tres divisoes horizontais no cinzento da borda: sugerem altura sem virar
     * grelha. Nenhuma vertical — o eixo do tempo nao tem marcas para justificar
     * uma linha, e 60 riscos verticais eram ruido puro. */
    lv_chart_set_div_line_count(grafico, 3, 0);
    lv_obj_set_style_line_color(grafico, lv_color_hex(COR_BORDA), LV_PART_MAIN);
    lv_obj_set_style_line_width(grafico, 1, LV_PART_MAIN);

    serie = lv_chart_add_series(grafico, lv_color_hex(COR_TEXTO),
                                LV_CHART_AXIS_PRIMARY_Y);
    /* A linha de dados domina: 2 px e a cor do texto. Nao ha cor de estado aqui —
     * quem esta em alarme diz-se no valor e por escrito, nao pela curva. */
    lv_obj_set_style_line_width(grafico, 2, LV_PART_ITEMS);
    lv_obj_set_style_width(grafico, 0, LV_PART_INDICATOR);
    lv_obj_set_style_height(grafico, 0, LV_PART_INDICATOR);

    /* Depois do grafico: irmaos criados a seguir desenham por cima. */
    linha_min = criar_linha_limite(tela_detalhe);
    linha_max = criar_linha_limite(tela_detalhe);
    rot_min = criar_rot_goteira(tela_detalhe);
    rot_max = criar_rot_goteira(tela_detalhe);

    lv_timer_create(ao_bater, 1000, NULL);
    return tela_detalhe;
}
