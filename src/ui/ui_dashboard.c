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

unsigned ui_rotacao_s = 8;
unsigned ui_retoma_s = 15;
unsigned ui_esteira_px_s = 32;

static lv_obj_t *paginador;   /* lv_tileview: uma coluna por pagina */
static lv_obj_t *paginas[UI_MAX_SENSORES];
static size_t n_paginas;
static bool grade_suja;

static lv_timer_t *timer_carrossel;
static size_t pagina_atual;
static uint32_t segurar_ate_ms;   /* alarme segura a pagina por um tempo */
static int com_alarme;            /* a coluna de alarmes esta presente */

/* A Montserrat embutida no LVGL para nos 48 px. A densidade 1 existe para se
 * ler do fundo do corredor (spec §3.1, 6+ m) e isso pede 96 px, portanto a
 * fonte e gerada — ver o cabecalho do fonte_valor_96.c. */
LV_FONT_DECLARE(fonte_valor_96);

static const lv_font_t *fonte_do_valor(int densidade) {
    switch (ui_calc_densidade_valida(densidade)) {
        case 1:  return &fonte_valor_96;
        case 6:  return &lv_font_montserrat_40;
        case 12: return &lv_font_montserrat_28;
        default: return &lv_font_montserrat_48;
    }
}

/* O sensor vem no user_data, nao da posicao do toque: a grade muda de largura
 * quando a coluna de alarmes entra (784 -> 624 px) e os tiles trocam de sitio,
 * mas o par tile/sensor e ligado no criar_tile e a reconstrucao volta a liga-lo.
 * Deduzir o sensor da coordenada e que abriria o vizinho. */
static void ao_tocar_tile(lv_event_t *ev) {
    ui_detalhe_mostrar(lv_event_get_user_data(ev));
}

static void criar_tile(ui_sensor_t *s, lv_obj_t *pagina, int larg, int alt) {
    s->tile = lv_obj_create(pagina);
    lv_obj_set_size(s->tile, larg, alt);
    ui_estilo_cartao(s->tile);
    lv_obj_add_flag(s->tile, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s->tile, ao_tocar_tile, LV_EVENT_CLICKED, s);

    /* DOTS em vez de deixar crescer: na densidade 12 o tile tem 146 px e o
     * sensor_id encostava ao estado, lendo-se "CAM-03ABAIXO" numa palavra so.
     * Quem cede e o id, porque e o unico dos dois que se recupera — o tile abre
     * no detalhe com o nome inteiro, enquanto ABAIXO/ACIMA abreviado perdia a
     * direccao da violacao, que e a informacao que faz alguem agir.
     * A largura e definida no atualizar_tile, que e onde se sabe quanto e que o
     * estado esta a ocupar naquele momento. */
    s->rot_id = ui_rotulo(s->tile, s->sensor_id, &lv_font_montserrat_16, COR_TEXTO_FRACO);
    lv_label_set_long_mode(s->rot_id, LV_LABEL_LONG_MODE_DOTS);
    /* A altura TEM de ser fixada, senao o DOTS nao trunca nada: ele mantem o
     * tamanho do objecto, e com a altura em auto o rotulo cresce para baixo e
     * parte o id em duas linhas, empurrando o valor. Com uma linha de altura,
     * so lhe resta cortar e por as reticencias. */
    lv_obj_set_height(s->rot_id, lv_font_get_line_height(&lv_font_montserrat_16));
    lv_obj_align(s->rot_id, LV_ALIGN_TOP_LEFT, 0, 0);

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

/* ------------------------------------------------------------- carrossel --- */

/* O rodape NAO se escreve aqui. A animacao do tileview leva uns quantos quadros,
 * e escrever "3/3" antes de ela acabar punha o indicador a anunciar uma pagina
 * cujo conteudo ainda nao estava no vidro — apanhado em t9-voltou-22s.png, com
 * o rodape em 3/3 sobre a pagina 2. Quem escreve e o ao_mudar_pagina, que o
 * tileview dispara no fim do scroll, e serve os dois caminhos: este e o dedo.
 * Fica a atrasar em vez de a adiantar-se, e um indicador atrasado concorda com
 * o que se ve, enquanto um adiantado mente. */
static void ir_para_pagina(size_t p) {
    if (p >= n_paginas) return;
    pagina_atual = p;
    lv_tileview_set_tile_by_index(paginador, (uint32_t)p, 0, LV_ANIM_ON);
}

/* O tileview so avisa no fim do scroll. Sem isto, um deslize do dedo deixava o
 * rodape a mentir e a proxima batida do carrossel saltava a partir da pagina
 * errada. */
static void ao_mudar_pagina(lv_event_t *ev) {
    lv_obj_t *ativa = lv_tileview_get_tile_active(lv_event_get_target(ev));
    for (size_t p = 0; p < n_paginas; p++) {
        if (paginas[p] == ativa) {
            pagina_atual = p;
            break;
        }
    }
    ui_mostrar_pagina(pagina_atual, n_paginas);
}

static void ao_bater_carrossel(lv_timer_t *t) {
    (void)t;
    /* Uma pagina so nao roda: movimento sem motivo distrai. */
    if (n_paginas < 2) return;
    if (ui_rotacao_s == 0) return;
    if (!ui_movimento_permitido()) return;
    if (ui_agora_ms() < segurar_ate_ms) return;
    ir_para_pagina((pagina_atual + 1) % n_paginas);
}

void ui_dashboard_ir_para_sensor(const char *sensor_id) {
    /* U7 (alarme salta para a pagina do sensor) contra U8 (toque congela todo o
     * movimento): o spec nao resolvia o choque, e ganha o toque. A justificacao
     * escrita do U8 e "alvo em movimento faz abrir o alarme errado", e uma
     * pagina a saltar debaixo do dedo e exactamente esse dano. O alarme nao se
     * perde por nao saltarmos: fica na coluna, que existe para isso. */
    if (!ui_movimento_permitido()) return;

    for (size_t i = 0; i < ui_n_sensores; i++) {
        if (strcmp(ui_sensores[i].sensor_id, sensor_id) == 0) {
            ir_para_pagina(ui_calc_pagina_do_indice(i, ui_densidade));
            /* Segura, mas nao para sempre: enquanto o reconhecimento nao
             * existir, ficar preso aqui esconderia os outros 11 sensores.
             * O alarme continua visivel na coluna depois de o carrossel
             * seguir em frente — e para isso que a coluna existe. */
            segurar_ate_ms = ui_agora_ms() + ui_retoma_s * 1000;
            return;
        }
    }
}

/* Reconstruir a grade a cada alarme seria caro e desnecessario: a largura so
 * muda entre "ha coluna" e "nao ha". E marca-se sujo em vez de reconstruir aqui
 * mesmo, porque quem chama e a tarefa do leitor — uma oscilacao em volta do
 * limite daria uma rajada de reconstrucoes fora da tarefa do LVGL, que e a
 * receita da armadilha 11. */
void ui_dashboard_ajustar_largura(int tem_alarme) {
    if (com_alarme == tem_alarme) return;
    com_alarme = tem_alarme;
    ui_dashboard_marcar_sujo();
}

void ui_definir_ritmo(unsigned rotacao_s, unsigned retoma_s, unsigned esteira_px_s) {
    ui_lock();
    ui_rotacao_s = rotacao_s;
    ui_retoma_s = retoma_s;
    ui_esteira_px_s = esteira_px_s;
    if (timer_carrossel) {
        lv_timer_set_period(timer_carrossel, (rotacao_s ? rotacao_s : 8) * 1000);
    }
    ui_unlock();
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
    lv_obj_add_event_cb(paginador, ao_mudar_pagina, LV_EVENT_VALUE_CHANGED, NULL);
    ui_dashboard_reconstruir();
    timer_carrossel = lv_timer_create(ao_bater_carrossel, ui_rotacao_s * 1000, NULL);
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

    /* Com a coluna de alarmes presente sobram 624 px em vez de 784. */
    int larg_area = ui_calc_largura_grade(com_alarme);
    lv_obj_set_width(paginador, larg_area);
    const int gap = 8;
    int larg = (larg_area - gap * (colunas + 1)) / colunas;
    int alt = (ALTURA_CONTEUDO - gap * (linhas + 1)) / linhas;

    n_paginas = ui_calc_paginas(ui_n_sensores, d);
    if (pagina_atual >= n_paginas) pagina_atual = 0;
    ui_mostrar_pagina(pagina_atual, n_paginas);

    for (size_t p = 0; p < n_paginas; p++) {
        paginas[p] = lv_tileview_add_tile(paginador, (uint8_t)p, 0, LV_DIR_HOR);
        lv_obj_set_style_pad_all(paginas[p], gap, 0);
        lv_obj_set_style_pad_gap(paginas[p], gap, 0);
        lv_obj_set_flex_flow(paginas[p], LV_FLEX_FLOW_ROW_WRAP);
        lv_obj_clear_flag(paginas[p], LV_OBJ_FLAG_SCROLLABLE);
    }

    /* O lv_obj_clean poe o scroll de volta a zero, e o primeiro alarme chega
     * antes da reconstrucao que ele proprio provoca: sem repor a pagina aqui, o
     * salto do U7 era desfeito pelo refluxo da grade e o painel voltava a
     * pagina 1 com o sensor em alarme fora da vista. */
    lv_tileview_set_tile_by_index(paginador, (uint32_t)pagina_atual, 0, LV_ANIM_OFF);

    if (ui_n_sensores == 0) {
        /* Centrar pelo FLEX, nao pelo lv_obj_center: a pagina tem flex flow
         * (e o que arruma os tiles) e o layout reposiciona os filhos por cima
         * do align que o lv_obj_center escreve — o aviso ficava encostado ao
         * canto superior esquerdo. Apanhado na captura t11-zero-sensores.png. */
        lv_obj_set_flex_align(paginas[0], LV_FLEX_ALIGN_CENTER,
                              LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_t *aviso = ui_rotulo(paginas[0],
            "Sem sensores na configuracao\nAguardando config do Odoo",
            &lv_font_montserrat_20, COR_TEXTO_FRACO);
        lv_obj_set_style_text_align(aviso, LV_TEXT_ALIGN_CENTER, 0);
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

    /* Dar ao id o que sobra depois do estado. Medir em vez de reservar um valor
     * fixo: o estado tanto e "" (tile normal, id fica com a largura toda) como
     * "ACIMA", como um status cru do tipo "sensor_offline", que e bem mais
     * largo — uma reserva fixa ou desperdicava espaco no caso comum ou continuava
     * a deixar encostar no pior. O update_layout e preciso porque a largura do
     * estado so existe depois de o texto novo ser aplicado. */
    lv_obj_update_layout(s->tile);
    int32_t sobra = lv_obj_get_content_width(s->tile);
    if (estado[0] != '\0') sobra -= lv_obj_get_width(s->rot_estado) + 8;
    lv_obj_set_width(s->rot_id, sobra > 0 ? sobra : 0);
}
