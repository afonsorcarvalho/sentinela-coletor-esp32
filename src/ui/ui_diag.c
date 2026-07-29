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
#include "ui_historico_dados.h" /* UI_HIST_HORA */
#include "ui_interno.h"
#include "ui_tema.h"

/*
 * O Modbus RTU enderecai ate 247 escravos (0 e broadcast, 248-255 reservados),
 * mas um segmento RS-485 sem repetidor aguenta 32 nos — e esse o tecto fisico
 * que interessa. 8 era um numero inventado que DESCARTAVA em silencio o 9.
 * endereco em diante: quem instalasse um barramento maior via a tabela mentir
 * por omissao, sem um aviso em lado nenhum. A 12 bytes por linha, 32 custa 384
 * bytes de RAM — mais barato do que a duvida.
 * ponytail: se algum dia houver repetidores no barramento, isto sobe; ate la
 * gastar 247 linhas e pagar por um caso que a electronica nao permite.
 */
#define MAX_ENDERECOS 32

#define COL_ENDERECO 0
#define COL_ESTADO 1
#define COL_CRC 2
#define COL_LATENCIA 3

/* Sombra do que esta na tabela. O lv_table guarda texto, e o texto nao diz se a
 * linha deve ficar vermelha; o callback de desenho precisa do estado cru. */
typedef struct {
    uint8_t endereco;
    int respondendo;
    unsigned erros_crc; /* o valor CRU que o barramento reportou */
    unsigned base_crc;  /* quanto ja la estava quando se carregou em Zerar */
} linha_t;

static linha_t linhas[MAX_ENDERECOS];
static size_t n_linhas;

/* Vazio = a contar desde o arranque. Com conteudo = ha uma linha de base activa,
 * e o rotulo do botao diz desde quando. */
static char zerado_as[UI_HIST_HORA];

static lv_obj_t *tela_diag, *tabela, *titulo, *sombra_scroll, *rot_zerar;
static lv_obj_t *rot_wifi_d, *rot_mqtt_d, *rot_sd_d, *rot_selado, *rot_cfg,
    *rot_fonte_hora;

/*
 * A tabela cabe em 176 px — cabecalho e tres linhas e meia. Com o barramento
 * cheio, os enderecos de baixo existem e nao se veem, e o unico sinal disso era
 * uma barra de rolagem fina de 4 px. Num painel que ninguem toca, isso le-se
 * como "sao estes quatro": quem viesse ver porque e que um sensor falta podia
 * olhar para quatro linhas verdes e ir embora com o endereco morto por baixo da
 * dobra. Mesmo modo de falha do §5.2 do spec.
 *
 * Dois anuncios, porque resolvem coisas diferentes: a contagem no titulo diz
 * QUANTOS ha (verdade que a tabela sozinha nao consegue dizer), e a sombra no
 * rodape diz que a lista CONTINUA (afordancia — mostra que da para arrastar).
 * So a contagem deixaria o tecnico informado e sem saber o que fazer.
 */
/*
 * lv_obj_get_scroll_bottom devolve quanto conteudo sobra por baixo do que esta
 * visivel, ja descontado o scroll_y — portanto chega a zero sozinho quando se
 * rola ate ao fim, e a sombra apaga-se em vez de ficar a prometer conteudo que
 * ja nao ha. E preciso o update_layout antes: a tabela so recalcula a altura
 * propria no passo de layout, e sem ele a primeira leitura vem do tamanho velho.
 */
static void atualizar_sombra(lv_event_t *ev) {
    (void)ev;
    if (!sombra_scroll || !tabela) return;
    lv_obj_update_layout(tabela);
    if (lv_obj_get_scroll_bottom(tabela) > 0) {
        lv_obj_remove_flag(sombra_scroll, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(sombra_scroll, LV_OBJ_FLAG_HIDDEN);
    }
}

static void anunciar_scroll(void) {
    if (!titulo) return;
    /* Sem enderecos ainda, "0 enderecos" seria pior do que nada: no arranque le-se
     * como avaria do barramento quando e so a primeira varredura por chegar. */
    if (n_linhas == 0) {
        lv_label_set_text(titulo, "DIAGNOSTICO");
    } else {
        lv_label_set_text_fmt(titulo, n_linhas == 1 ? "DIAGNOSTICO - %u endereco"
                                                    : "DIAGNOSTICO - %u enderecos",
                              (unsigned)n_linhas);
    }
    atualizar_sombra(NULL);
}

/* ---------------------------------------------------------------- zerar --- */

/*
 * O contador de CRC nao e nosso. Chega em `ui_diag_atualizar` vindo de quem fala
 * com o barramento, e a prazo e o leitor Modbus da T9 quem o mantem. Um botao
 * que o apagasse de verdade destruia evidencia que o arquivo do dia pode
 * precisar — e o tecnico nem precisa disso: o que ele quer e CONTAR A PARTIR DE
 * AGORA, para avaliar uma intervencao sem os erros de ontem por cima.
 *
 * Por isso isto e uma linha de base, nao um reset: guarda-se quanto ja la
 * estava e mostra-se a diferenca. O contador cru continua intacto.
 */
static unsigned crc_mostrado(const linha_t *l) {
    /* Se o cru DESCEU abaixo da base, quem conta reiniciou (o dispositivo
     * arrancou, ou a T9 recriou o estado). Continuar a subtrair dava um numero
     * enorme por underflow; a leitura honesta e que a base deixou de valer. */
    if (l->erros_crc < l->base_crc) return l->erros_crc;
    return l->erros_crc - l->base_crc;
}

/*
 * A janela vai no botao e nao no cabecalho da coluna. Nao por gosto: "Erros CRC
 * (14:32)" pede ~260 px numa coluna de 190, e o lv_table nao trunca o que nao
 * cabe — QUEBRA a linha e duplica a altura do cabecalho. O botao ja tem 130 px
 * e e onde a accao aconteceu, portanto e onde faz sentido ler o que ela fez.
 *
 * Sem isto, um "0" depois de zerar le-se como "este barramento esta limpo",
 * quando quer dizer "limpo nos ultimos dois minutos". Um numero sem a sua
 * janela nao e uma medicao.
 */
static void atualizar_rotulo_zerar(void) {
    if (!rot_zerar) return;
    if (zerado_as[0]) {
        lv_label_set_text_fmt(rot_zerar, "Zerado %.5s", zerado_as);
    } else {
        lv_label_set_text(rot_zerar, "Zerar CRC");
    }
}

static void redesenhar_crc(void) {
    for (size_t i = 0; i < n_linhas; i++) {
        lv_table_set_cell_value_fmt(tabela, (uint32_t)i + 1, COL_CRC, "%u",
                                    crc_mostrado(&linhas[i]));
    }
}

static void ao_tocar_zerar(lv_event_t *ev) {
    (void)ev;
    for (size_t i = 0; i < n_linhas; i++) linhas[i].base_crc = linhas[i].erros_crc;
    snprintf(zerado_as, sizeof zerado_as, "%s", ui_relogio_hora());
    atualizar_rotulo_zerar();
    redesenhar_crc();
}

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
    /* Amarelo pelo que se VE, nao pelo cru: depois de zerar, uma coluna a zero
     * pintada de amarelo diria que ha problema onde a janela nova ainda nao viu
     * nenhum. */
    if (d->base.id2 == COL_CRC && crc_mostrado(l) > 0) {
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
            anunciar_scroll();
        }
        if (i < n_linhas) {
            linhas[i].endereco = endereco;
            linhas[i].respondendo = respondendo;
            linhas[i].erros_crc = erros_crc;

            uint32_t r = (uint32_t)i + 1;
            lv_table_set_cell_value_fmt(tabela, r, COL_ENDERECO, "%u", endereco);
            lv_table_set_cell_value(tabela, r, COL_ESTADO,
                                    respondendo ? "responde" : "sem resposta");
            lv_table_set_cell_value_fmt(tabela, r, COL_CRC, "%u",
                                        crc_mostrado(&linhas[i]));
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
                            const char *motivo_mqtt, int sd_ok,
                            unsigned long sd_livre_kb,
                            const char *ultimo_selado, int config_versao,
                            const char *fonte_hora) {
    ui_lock();
    if (rot_wifi_d) {
        lv_label_set_text_fmt(rot_wifi_d, "WiFi: %s   %d dBm",
                              ssid && *ssid ? ssid : "(sem SSID)", rssi);
        lv_obj_set_style_text_color(
            rot_wifi_d, lv_color_hex(ssid && *ssid ? COR_TEXTO : COR_OFFLINE), 0);
        pintar_mqtt(mqtt_ok, motivo_mqtt);
        if (sd_ok) {
            lv_label_set_text_fmt(rot_sd_d, "SD livre: %lu MB", sd_livre_kb / 1024UL);
            lv_obj_set_style_text_color(rot_sd_d, lv_color_hex(COR_TEXTO), 0);
        } else {
            lv_label_set_text(rot_sd_d, "SD livre: sem cartao");
            lv_obj_set_style_text_color(rot_sd_d, lv_color_hex(COR_ALARME), 0);
        }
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

    titulo = ui_rotulo(tela_diag, "DIAGNOSTICO", &lv_font_montserrat_20,
                       COR_TEXTO_FRACO);
    lv_obj_align(titulo, LV_ALIGN_TOP_LEFT, 148, 12);

    /* "Zerar CRC" e nao "Limpar": limpar sugere que os erros desaparecem, e o
     * contador cru fica onde estava — isto so move o ponto de partida da conta.
     * Canto direito, a altura do "< Voltar": a linha de cima e a das accoes, e
     * um botao no meio da tabela roubava altura a unica coisa que ali interessa. */
    lv_obj_t *zerar = lv_obj_create(tela_diag);
    lv_obj_set_size(zerar, 130, 34);
    lv_obj_align(zerar, LV_ALIGN_TOP_RIGHT, -12, 6);
    ui_estilo_cartao(zerar);
    lv_obj_add_flag(zerar, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(zerar, ao_tocar_zerar, LV_EVENT_CLICKED, NULL);
    rot_zerar = ui_rotulo(zerar, "Zerar CRC", &lv_font_montserrat_16, COR_TEXTO);
    lv_obj_center(rot_zerar);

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
    lv_obj_add_event_cb(tabela, atualizar_sombra, LV_EVENT_SCROLL, NULL);

    /* Sombra a desvanecer no rodape da tabela: diz que a lista continua. Fica
     * irma da tabela e nao filha, senao rolava com o conteudo e desaparecia
     * exactamente quando era precisa. Alinhada ao fundo da tabela, 1 px para
     * dentro para nao tapar a moldura.
     * Sem CLICKABLE e sem SCROLLABLE: e decoracao por cima da area de arrasto,
     * e roubar o toque aqui deixaria a tabela sem se poder rolar nos ultimos
     * 28 px — que e onde o dedo pousa para arrastar para cima. */
    sombra_scroll = lv_obj_create(tela_diag);
    lv_obj_set_size(sombra_scroll, 774, 28);
    lv_obj_align_to(sombra_scroll, tabela, LV_ALIGN_OUT_BOTTOM_MID, 0, -29);
    lv_obj_remove_flag(sombra_scroll, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(sombra_scroll, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_border_width(sombra_scroll, 0, 0);
    lv_obj_set_style_radius(sombra_scroll, 0, 0);
    lv_obj_set_style_pad_all(sombra_scroll, 0, 0);
    lv_obj_set_style_bg_color(sombra_scroll, lv_color_hex(COR_FUNDO), 0);
    lv_obj_set_style_bg_grad_color(sombra_scroll, lv_color_hex(COR_FUNDO), 0);
    lv_obj_set_style_bg_grad_dir(sombra_scroll, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_main_opa(sombra_scroll, LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_grad_opa(sombra_scroll, LV_OPA_COVER, 0);
    lv_obj_add_flag(sombra_scroll, LV_OBJ_FLAG_HIDDEN);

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
