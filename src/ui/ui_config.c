/*
 * Tela de configuracao / provisionamento (design §6, linha "Provisionamento").
 *
 * Existe para eliminar o cabo serial e o portal cativo: o tecnico chega ao
 * painel, digita o PIN, e ve WiFi, broker, coletor_id e credencial FTP no mesmo
 * sitio onde ja estava de pe. O QR da chave publica fecha o enrollment no Odoo
 * sem ninguem transcrever 178 caracteres de PEM a mao.
 *
 * Duas fases na mesma tela cheia, e a segunda so existe depois da primeira:
 *   fase 1 — PIN de 4 digitos, teclado numerico, campo mascarado
 *   fase 2 — campos + botao da chave publica
 * Sair (o "< Voltar") volta sempre a fase 1: uma tela de provisionamento que
 * fica destrancada depois da primeira visita nao esta protegida por PIN nenhum,
 * esta protegida pela sorte de ninguem passar por ali a seguir.
 *
 * O QUE PERSISTE: o PIN ("coletor"/"pin_ui"), o WiFi ("wifi_ssid"/"wifi_senha"),
 * o broker e a identidade ("mqtt_host", "mqtt_porta", "coletor_id", "hub_id") e
 * a credencial FTP ("ftp_user"/"ftp_senha"). O PIN aplica-se na hora (o
 * pin_gravar actualiza o pin_guardado); todo o resto so entra em uso no REINICIO
 * seguinte, e a tela diz isso por escrito — um tecnico que ache que gravar
 * tambem aplica perde uma viagem.
 *
 * Estes furaram a fila da T11 porque sao os nos de que tudo o resto depende: sem
 * rede nao ha broker, nao ha hora por NTP, e o proprio agente de configuracao
 * nao teria por onde chegar; sem credencial FTP o Hub nao tem como puxar o
 * arquivo assinado, e o config_publisher.py do Odoo ainda nao envia campo FTP
 * nenhum — hoje esta tela e a unica origem que existe.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_err.h"
#include "esp_log.h"
#include "nvs.h"
#include "nvs_flash.h"

#include "ui.h"
#include "ui_calc.h"
#include "ui_interno.h"
#include "ui_tema.h"

#define NVS_NAMESPACE "coletor"
#define NVS_CHAVE_PIN "pin_ui"
#define NVS_CHAVE_SSID "wifi_ssid"
#define NVS_CHAVE_SENHA "wifi_senha"
#define NVS_CHAVE_BROKER "mqtt_host"
#define NVS_CHAVE_PORTA "mqtt_porta"
#define NVS_CHAVE_COLETOR "coletor_id"
#define NVS_CHAVE_HUB "hub_id"
/* Exactamente as chaves que o src/app/main.c (ftp_credenciais) le no arranque
 * para passar ao ftpd_iniciar. Se divergirem, o FTP nao arranca e nada aqui o
 * diz. */
#define NVS_CHAVE_FTP_USER "ftp_user"
#define NVS_CHAVE_FTP_SENHA "ftp_senha"
/* Os buffers do main.c: char ftp_user[33], ftp_senha[65]. Mais do que isto e o
 * nvs_get_str de la devolve INVALID_LENGTH, cai no default e o servidor fica em
 * baixo — com o ecra a dizer "gravado". Trava-se no campo, nao depois.
 *
 * O lv_textarea_set_max_length conta CARACTERES, nao bytes: com o teclado deste
 * ecra, que so produz ASCII, sao a mesma coisa e o limite aguenta. Um teclado
 * que um dia produza multibyte torna 32 caracteres em ate 128 bytes e o limite
 * deixa de proteger o buffer — nessa altura, medir o strlen no ao_gravar_ftp. */
#define FTP_USER_MAX 32
#define FTP_SENHA_MAX 64
#define PIN_FABRICA "0000"
#define PIN_DIGITOS 4

#define ALT_TECLADO 190
#define TOPO_CAMPOS 100
#define ALT_CAMPOS (480 - TOPO_CAMPOS - 8)
/* Com o teclado em cima, a area util acaba onde ele comeca. Nao e cosmetica:
 * um campo tapado pelo proprio teclado que o esta a preencher e inutilizavel, e
 * e o modo de falha classico de 800x480. */
#define ALT_CAMPOS_TECLADO (480 - ALT_TECLADO - TOPO_CAMPOS - 4)

#define LARG_CELULA 370

/*
 * EXEMPLO, NAO E A CHAVE DESTE COLETOR.
 *
 * O assinador (T7 do plano do firmware) e quem gera a chave em NVS no primeiro
 * boot e exporta o PEM e o fingerprint; ele ainda nao existe. Estes dois
 * literais estao aqui so para o QR e o texto grande terem forma e tamanho reais
 * — ler este QR com o telemovel devolve um PEM que nao serve para enrolar nada.
 * Quando a T7 aterrar, trocar por ui_assinador_pem() / _fingerprint().
 */
static const char PEM_EXEMPLO[] =
    "-----BEGIN PUBLIC KEY-----\n"
    "MFkwEwYHKoZIzj0CAQYIKoZIzj0DAQcDQgAEEXEMPLOnaoUseEmProducaoX9kQ2\n"
    "7ZrJ0mV5tGqLd3wCbA8fH1sPzYvN4eRkTuMiXoBpAqLsDfGhJkNmOpQrStUvWxYz\n"
    "-----END PUBLIC KEY-----\n";
static const char FINGERPRINT_EXEMPLO[] = "3F2A 9C41 D7B8 06E5";

/* ------------------------------------------------------------- estado --- */

static lv_obj_t *tela_config;
static lv_obj_t *painel_pin, *painel_campos, *painel_chave;
static lv_obj_t *rot_pin_mascara, *rot_pin_erro, *rot_pin_fabrica;
static lv_obj_t *campos, *teclado, *bt_chave;
static lv_obj_t *ta_ssid, *ta_senha_wifi, *ta_broker, *ta_porta, *ta_coletor_id,
    *ta_ftp_user, *ta_ftp_senha, *ta_pin_novo;
static lv_obj_t *ta_hub_id;
static lv_obj_t *rot_wifi_gravado, *rot_broker_gravado, *rot_ftp_gravado;
static lv_obj_t *rot_pin_gravado;

/* Nunca sai daqui: nao vai a log, nao vai a serial, nao vai ao ecra. */
static char pin_guardado[8];
static char pin_digitado[PIN_DIGITOS + 1];
static int pin_e_de_fabrica;

/* ---------------------------------------------------------------- NVS --- */

static void nvs_garantir(void) {
    static int feito;
    if (feito) return;
    feito = 1;
    /*
     * NAO apagar o NVS aqui, por mais tentador que o ESP_ERR_NVS_NO_FREE_PAGES
     * seja. Desde a T7 este namespace guarda a chave privada EC ("ec_priv"), e
     * ela NAO SE RECUPERA: um nvs_flash_erase troca um PIN esquecido (que se
     * repoe em 10 segundos no painel) pela identidade do aparelho, e por todos
     * os arquivos que ele ja assinou, que passam a nao verificar contra a chave
     * enrolada no Odoo.
     *
     * O que acontece agora se o NVS encher ou uma pagina se estragar: o
     * nvs_open a seguir falha, o PIN cai no de fabrica e a tela diz isso em
     * cima. Degradar para o PIN de fabrica e recuperavel; apagar a chave nao e.
     */
    esp_err_t e = nvs_flash_init();
    if (e != ESP_OK) {
        ESP_LOGE("ui_config", "nvs_flash_init: %s (config e PIN indisponiveis)",
                 esp_err_to_name(e));
    }
}

static void pin_carregar(void) {
    nvs_garantir();
    snprintf(pin_guardado, sizeof pin_guardado, "%s", PIN_FABRICA);

    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &h) == ESP_OK) {
        char lido[8];
        size_t n = sizeof lido;
        if (nvs_get_str(h, NVS_CHAVE_PIN, lido, &n) == ESP_OK &&
            strlen(lido) == PIN_DIGITOS) {
            snprintf(pin_guardado, sizeof pin_guardado, "%s", lido);
        }
        nvs_close(h);
    }
    pin_e_de_fabrica = strcmp(pin_guardado, PIN_FABRICA) == 0;
}

static int pin_gravar(const char *novo) {
    nvs_garantir();
    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h) != ESP_OK) return 0;
    esp_err_t e = nvs_set_str(h, NVS_CHAVE_PIN, novo);
    if (e == ESP_OK) e = nvs_commit(h);
    nvs_close(h);
    if (e != ESP_OK) return 0;
    snprintf(pin_guardado, sizeof pin_guardado, "%s", novo);
    pin_e_de_fabrica = strcmp(pin_guardado, PIN_FABRICA) == 0;
    return 1;
}

/* --------------------------------------------------------------- fases --- */

static void teclado_esconder(void) {
    if (!teclado) return;
    lv_obj_add_flag(teclado, LV_OBJ_FLAG_HIDDEN);
    lv_keyboard_set_textarea(teclado, NULL);
    lv_obj_set_height(campos, ALT_CAMPOS);
}

/* O mascarado e feito a mao, com asteriscos, e nao com o password mode do
 * lv_textarea: esse mostra o caracter durante 1,5 s antes de o tapar, e uma
 * captura de ecra (ou um ombro) apanhada nessa janela le o digito. */
static void pin_pintar(void) {
    char m[PIN_DIGITOS * 2] = {0};
    size_t n = strlen(pin_digitado);
    for (size_t i = 0; i < PIN_DIGITOS; i++) {
        m[i * 2] = (i < n) ? '*' : '_';
        m[i * 2 + 1] = ' ';
    }
    m[PIN_DIGITOS * 2 - 1] = '\0';
    lv_label_set_text(rot_pin_mascara, m);
}

static void ir_para_fase_pin(void) {
    pin_digitado[0] = '\0';
    pin_pintar();
    lv_obj_add_flag(rot_pin_erro, LV_OBJ_FLAG_HIDDEN);
    teclado_esconder();
    lv_obj_add_flag(painel_campos, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(painel_chave, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(painel_pin, LV_OBJ_FLAG_HIDDEN);
    /* A chave publica nao e segredo, mas o botao vive na fase 2: com ele em
     * cima da fase do PIN, metade da tela protegida abre sem PIN e o ecra
     * deixa de dizer com clareza o que esta trancado. */
    lv_obj_add_flag(bt_chave, LV_OBJ_FLAG_HIDDEN);
    if (pin_e_de_fabrica) {
        lv_obj_clear_flag(rot_pin_fabrica, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(rot_pin_fabrica, LV_OBJ_FLAG_HIDDEN);
    }
}

static void ir_para_fase_campos(void) {
    lv_obj_add_flag(painel_pin, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(painel_chave, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(painel_campos, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(bt_chave, LV_OBJ_FLAG_HIDDEN);
}

/* ------------------------------------------------------------- eventos --- */

static void ao_tocar_voltar(lv_event_t *ev) {
    (void)ev;
    ir_para_fase_pin();
    ui_voltar_ao_dashboard();
}

static void ao_tocar_tecla_pin(lv_event_t *ev) {
    lv_obj_t *bm = lv_event_get_target(ev);
    const char *t = lv_buttonmatrix_get_button_text(
        bm, lv_buttonmatrix_get_selected_button(bm));
    if (!t) return;

    if (t[0] == 'L') { /* Limpar */
        pin_digitado[0] = '\0';
        lv_obj_add_flag(rot_pin_erro, LV_OBJ_FLAG_HIDDEN);
        pin_pintar();
        return;
    }

    size_t n = strlen(pin_digitado);
    if (n >= PIN_DIGITOS) return;
    pin_digitado[n] = t[0];
    pin_digitado[n + 1] = '\0';
    lv_obj_add_flag(rot_pin_erro, LV_OBJ_FLAG_HIDDEN);
    pin_pintar();

    if (n + 1 < PIN_DIGITOS) return;

    if (strcmp(pin_digitado, pin_guardado) == 0) {
        pin_digitado[0] = '\0';
        pin_pintar();
        ir_para_fase_campos();
    } else {
        /* Recusa e limpa. Sem contagem de tentativas nem bloqueio temporizado:
         * ponytail: quem chega ao painel ja esta fisicamente a frente dele, e um
         * bloqueio que tranca o tecnico fora numa sala tecnica custa mais do que
         * evita. Se um dia o painel ficar em corredor publico, e aqui que entra
         * o atraso progressivo. */
        pin_digitado[0] = '\0';
        pin_pintar();
        lv_obj_clear_flag(rot_pin_erro, LV_OBJ_FLAG_HIDDEN);
    }
}

static void ao_tocar_campo(lv_event_t *ev) {
    lv_obj_t *ta = lv_event_get_target(ev);
    lv_keyboard_set_textarea(teclado, ta);
    lv_keyboard_set_mode(teclado, ta == ta_pin_novo || ta == ta_porta
                                      ? LV_KEYBOARD_MODE_NUMBER
                                      : LV_KEYBOARD_MODE_TEXT_LOWER);
    lv_obj_clear_flag(teclado, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(teclado);

    /* Encolher a area util E rolar ate a celula: so encolher deixava o campo
     * fora do recorte, e so rolar nao servia de nada enquanto a area continuasse
     * a passar por baixo do teclado. */
    lv_obj_set_height(campos, ALT_CAMPOS_TECLADO);
    lv_obj_update_layout(campos);
    lv_obj_scroll_to_view(lv_obj_get_parent(ta), LV_ANIM_OFF);
}

static void ao_fechar_teclado(lv_event_t *ev) {
    (void)ev;
    teclado_esconder();
}

static void ao_gravar_pin(lv_event_t *ev) {
    (void)ev;
    const char *novo = lv_textarea_get_text(ta_pin_novo);
    if (strlen(novo) != PIN_DIGITOS) {
        lv_label_set_text(rot_pin_gravado, "PIN novo: precisa de 4 digitos");
        lv_obj_set_style_text_color(rot_pin_gravado, lv_color_hex(COR_ALARME), 0);
    } else if (pin_gravar(novo)) {
        lv_textarea_set_text(ta_pin_novo, "");
        lv_label_set_text(rot_pin_gravado, "PIN novo gravado em NVS");
        lv_obj_set_style_text_color(rot_pin_gravado, lv_color_hex(COR_OK), 0);
    } else {
        lv_label_set_text(rot_pin_gravado, "PIN novo: falha a gravar no NVS");
        lv_obj_set_style_text_color(rot_pin_gravado, lv_color_hex(COR_ALARME), 0);
    }
    teclado_esconder();
}

/*
 * O WiFi grava aqui e nao espera pela T11: sem rede nao ha broker, nem hora por
 * NTP, nem forma de o agente de configuracao chegar sequer ao aparelho. E o no
 * que tem de ser desatado primeiro, e a senha nunca passa pelo repositorio —
 * entra pelo painel, como no provisionamento real.
 */
static int wifi_gravar(const char *ssid, const char *senha) {
    nvs_garantir();
    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h) != ESP_OK) return 0;
    esp_err_t e = nvs_set_str(h, NVS_CHAVE_SSID, ssid);
    if (e == ESP_OK) e = nvs_set_str(h, NVS_CHAVE_SENHA, senha);
    if (e == ESP_OK) e = nvs_commit(h);
    nvs_close(h);
    return e == ESP_OK;
}

static void ao_gravar_wifi(lv_event_t *ev) {
    (void)ev;
    const char *ssid = lv_textarea_get_text(ta_ssid);
    if (strlen(ssid) == 0) {
        lv_label_set_text(rot_wifi_gravado, "WiFi: o SSID nao pode ficar vazio");
        lv_obj_set_style_text_color(rot_wifi_gravado, lv_color_hex(COR_ALARME), 0);
    } else if (wifi_gravar(ssid, lv_textarea_get_text(ta_senha_wifi))) {
        lv_label_set_text(rot_wifi_gravado, "WiFi gravado. Reiniciar para ligar.");
        lv_obj_set_style_text_color(rot_wifi_gravado, lv_color_hex(COR_OK), 0);
    } else {
        lv_label_set_text(rot_wifi_gravado, "WiFi: falha a gravar no NVS");
        lv_obj_set_style_text_color(rot_wifi_gravado, lv_color_hex(COR_ALARME), 0);
    }
    teclado_esconder();
}

/*
 * O broker e a identidade seguem o WiFi e nao esperam pela T11, pela mesma
 * razao: o `coletor_id` e o `hub_id` entram nos TOPICOS, e publicar num topico
 * errado e indistinguivel de nao publicar — o Hub simplesmente nao ouve, sem
 * erro nenhum de nenhum dos lados.
 */
static int broker_gravar(const char *host, const char *porta, const char *coletor,
                         const char *hub) {
    nvs_garantir();
    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h) != ESP_OK) return 0;
    esp_err_t e = nvs_set_str(h, NVS_CHAVE_BROKER, host);
    if (e == ESP_OK) e = nvs_set_u16(h, NVS_CHAVE_PORTA, (uint16_t)atoi(porta));
    if (e == ESP_OK) e = nvs_set_str(h, NVS_CHAVE_COLETOR, coletor);
    if (e == ESP_OK) e = nvs_set_str(h, NVS_CHAVE_HUB, hub);
    if (e == ESP_OK) e = nvs_commit(h);
    nvs_close(h);
    return e == ESP_OK;
}

static void ao_gravar_broker(lv_event_t *ev) {
    (void)ev;
    const char *host = lv_textarea_get_text(ta_broker);
    const char *coletor = lv_textarea_get_text(ta_coletor_id);
    const char *hub = lv_textarea_get_text(ta_hub_id);
    if (!host[0] || !coletor[0] || !hub[0]) {
        lv_label_set_text(rot_broker_gravado, "Broker: host, coletor_id e hub_id sao obrigatorios");
        lv_obj_set_style_text_color(rot_broker_gravado, lv_color_hex(COR_ALARME), 0);
    } else if (broker_gravar(host, lv_textarea_get_text(ta_porta), coletor, hub)) {
        lv_label_set_text(rot_broker_gravado, "Broker gravado. Reiniciar para ligar.");
        lv_obj_set_style_text_color(rot_broker_gravado, lv_color_hex(COR_OK), 0);
    } else {
        lv_label_set_text(rot_broker_gravado, "Broker: falha a gravar no NVS");
        lv_obj_set_style_text_color(rot_broker_gravado, lv_color_hex(COR_ALARME), 0);
    }
    teclado_esconder();
}

/*
 * A credencial FTP segue o WiFi e o broker pela mesma razao, levada ao extremo:
 * o config_publisher.py do Odoo ainda nao envia campo FTP nenhum, portanto sem
 * esta tela um coletor de fabrica nao tem NENHUM caminho para ficar com o
 * servidor de pe — e sem servidor o Hub nao puxa o arquivo assinado.
 */
static int ftp_gravar(const char *user, const char *senha) {
    nvs_garantir();
    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h) != ESP_OK) return 0;
    esp_err_t e = nvs_set_str(h, NVS_CHAVE_FTP_USER, user);
    if (e == ESP_OK) e = nvs_set_str(h, NVS_CHAVE_FTP_SENHA, senha);
    if (e == ESP_OK) e = nvs_commit(h);
    nvs_close(h);
    return e == ESP_OK;
}

static void ao_gravar_ftp(lv_event_t *ev) {
    (void)ev;
    const char *user = lv_textarea_get_text(ta_ftp_user);
    const char *senha = lv_textarea_get_text(ta_ftp_senha);
    /* Os dois obrigatorios, ao contrario do WiFi (que aceita rede aberta): este
     * servidor expoe o cartao onde mora a prova, e um FTP sem senha por cima
     * dele e pior do que nao haver FTP. O ftpd_iniciar tambem recusa, mas so no
     * arranque seguinte e so no log — recusar aqui e a unica recusa que o
     * tecnico chega a ver. */
    if (!user[0] || !senha[0]) {
        lv_label_set_text(rot_ftp_gravado,
                          "FTP: utilizador e senha obrigatorios. NADA gravado.");
        lv_obj_set_style_text_color(rot_ftp_gravado, lv_color_hex(COR_ALARME), 0);
    } else if (ftp_gravar(user, senha)) {
        /* A senha nao vai a log em lado nenhum, e o campo continua mascarado:
         * o ecra ja a esconde, nao e o log que a vai desfazer. */
        lv_label_set_text(rot_ftp_gravado, "FTP gravado. Reiniciar para servir.");
        lv_obj_set_style_text_color(rot_ftp_gravado, lv_color_hex(COR_OK), 0);
    } else {
        lv_label_set_text(rot_ftp_gravado, "FTP: falha a gravar no NVS");
        lv_obj_set_style_text_color(rot_ftp_gravado, lv_color_hex(COR_ALARME), 0);
    }
    teclado_esconder();
}

static void ao_tocar_chave(lv_event_t *ev) {
    (void)ev;
    teclado_esconder();
    lv_obj_clear_flag(painel_chave, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(painel_chave);
}

static void ao_fechar_chave(lv_event_t *ev) {
    (void)ev;
    lv_obj_add_flag(painel_chave, LV_OBJ_FLAG_HIDDEN);
}

/* --------------------------------------------------------------- monta --- */

static lv_obj_t *botao(lv_obj_t *pai, const char *texto, int larg,
                       lv_event_cb_t cb) {
    lv_obj_t *b = lv_obj_create(pai);
    lv_obj_set_size(b, larg, 34);
    ui_estilo_cartao(b);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *r = ui_rotulo(b, texto, &lv_font_montserrat_16, COR_TEXTO);
    lv_obj_center(r);
    return b;
}

static lv_obj_t *celula(lv_obj_t *pai, const char *rotulo, const char *dica,
                        int senha) {
    lv_obj_t *cel = lv_obj_create(pai);
    lv_obj_set_size(cel, LARG_CELULA, 58);
    lv_obj_set_style_bg_opa(cel, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(cel, 0, 0);
    lv_obj_set_style_pad_all(cel, 0, 0);
    lv_obj_set_style_pad_gap(cel, 2, 0);
    lv_obj_set_flex_flow(cel, LV_FLEX_FLOW_COLUMN);
    lv_obj_clear_flag(cel, LV_OBJ_FLAG_SCROLLABLE);

    ui_rotulo(cel, rotulo, &lv_font_montserrat_16, COR_TEXTO_FRACO);

    lv_obj_t *ta = lv_textarea_create(cel);
    lv_obj_set_size(ta, lv_pct(100), 34);
    lv_textarea_set_one_line(ta, true);
    lv_textarea_set_placeholder_text(ta, dica);
    if (senha) lv_textarea_set_password_mode(ta, true);
    lv_obj_set_style_bg_color(ta, lv_color_hex(COR_FUNDO), 0);
    lv_obj_set_style_border_color(ta, lv_color_hex(COR_BORDA), 0);
    lv_obj_set_style_border_width(ta, 1, 0);
    lv_obj_set_style_radius(ta, 4, 0);
    lv_obj_set_style_pad_all(ta, 5, 0);
    lv_obj_set_style_text_color(ta, lv_color_hex(COR_TEXTO), 0);
    lv_obj_set_style_text_font(ta, &lv_font_montserrat_16, 0);
    /* Cinzento de offline no placeholder: com a cor do texto normal (o que a
     * cor do objecto herdava), "192.168.1.10" lia-se como valor ja configurado,
     * e nenhum destes campos tem valor nenhum. */
    lv_obj_set_style_text_color(ta, lv_color_hex(COR_OFFLINE),
                                LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_add_event_cb(ta, ao_tocar_campo, LV_EVENT_CLICKED, NULL);
    return ta;
}

static void montar_fase_pin(void) {
    painel_pin = lv_obj_create(tela_config);
    lv_obj_set_size(painel_pin, UI_LARGURA_PAINEL, 480 - 44);
    lv_obj_align(painel_pin, LV_ALIGN_TOP_LEFT, 0, 44);
    lv_obj_set_style_bg_opa(painel_pin, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(painel_pin, 0, 0);
    lv_obj_set_style_pad_all(painel_pin, 0, 0);
    lv_obj_clear_flag(painel_pin, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *t = ui_rotulo(painel_pin, "Introduza o PIN de 4 digitos",
                            &lv_font_montserrat_20, COR_TEXTO);
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 6);

    lv_obj_t *caixa = lv_obj_create(painel_pin);
    lv_obj_set_size(caixa, 220, 54);
    lv_obj_align(caixa, LV_ALIGN_TOP_MID, 0, 38);
    ui_estilo_cartao(caixa);
    rot_pin_mascara = ui_rotulo(caixa, "_ _ _ _", &lv_font_montserrat_28, COR_TEXTO);
    lv_obj_center(rot_pin_mascara);

    rot_pin_erro = ui_rotulo(painel_pin, "PIN incorreto", &lv_font_montserrat_20,
                             COR_ALARME);
    lv_obj_align(rot_pin_erro, LV_ALIGN_TOP_MID, 0, 100);
    lv_obj_add_flag(rot_pin_erro, LV_OBJ_FLAG_HIDDEN);

    static const char *mapa[] = {"1", "2", "3", "\n", "4", "5", "6", "\n",
                                 "7", "8", "9", "\n", "Limpar", "0", "", NULL};
    lv_obj_t *bm = lv_buttonmatrix_create(painel_pin);
    lv_buttonmatrix_set_map(bm, mapa);
    lv_obj_set_size(bm, 300, 216);
    lv_obj_align(bm, LV_ALIGN_TOP_MID, 0, 130);
    lv_obj_set_style_bg_opa(bm, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(bm, 0, 0);
    lv_obj_set_style_pad_all(bm, 0, 0);
    lv_obj_set_style_pad_gap(bm, 6, 0);
    lv_obj_set_style_bg_color(bm, lv_color_hex(COR_SUPERFICIE), LV_PART_ITEMS);
    lv_obj_set_style_bg_opa(bm, LV_OPA_COVER, LV_PART_ITEMS);
    lv_obj_set_style_border_color(bm, lv_color_hex(COR_BORDA), LV_PART_ITEMS);
    lv_obj_set_style_border_width(bm, 1, LV_PART_ITEMS);
    lv_obj_set_style_radius(bm, 6, LV_PART_ITEMS);
    lv_obj_set_style_text_color(bm, lv_color_hex(COR_TEXTO), LV_PART_ITEMS);
    lv_obj_set_style_text_font(bm, &lv_font_montserrat_20, LV_PART_ITEMS);
    lv_obj_add_event_cb(bm, ao_tocar_tecla_pin, LV_EVENT_VALUE_CHANGED, NULL);

    /* Enquanto o PIN for o de fabrica, a tela diz que qualquer pessoa que tenha
     * lido o manual entra. Nao e decoracao: o default e publico. */
    rot_pin_fabrica = ui_rotulo(
        painel_pin,
        /* Travessao nao: a montserrat embutida so traz ASCII, e o U+2014 sai
         * como quadrado vazio no meio do aviso (visto em t8-pin-fabrica.png). */
        "PIN DE FABRICA ACTIVO: qualquer pessoa com o manual entra.\n"
        "Troque-o em Configuracao > PIN novo assim que possivel.",
        &lv_font_montserrat_16, COR_ATENCAO);
    lv_obj_set_style_text_align(rot_pin_fabrica, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(rot_pin_fabrica, LV_ALIGN_BOTTOM_MID, 0, -8);
}

static void montar_fase_campos(void) {
    painel_campos = lv_obj_create(tela_config);
    lv_obj_set_size(painel_campos, UI_LARGURA_PAINEL, 480 - 44);
    lv_obj_align(painel_campos, LV_ALIGN_TOP_LEFT, 0, 44);
    lv_obj_set_style_bg_opa(painel_campos, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(painel_campos, 0, 0);
    lv_obj_set_style_pad_all(painel_campos, 0, 0);
    lv_obj_clear_flag(painel_campos, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(painel_campos, LV_OBJ_FLAG_HIDDEN);

    /* Design §5.2, palavra por palavra. Sem isto, alguem configura em campo, o
     * Odoo sobrepoe-se, e o tecnico conclui que o painel esta avariado. */
    lv_obj_t *aviso = lv_obj_create(painel_campos);
    lv_obj_set_size(aviso, 776, 50);
    lv_obj_align(aviso, LV_ALIGN_TOP_LEFT, 12, 0);
    ui_estilo_cartao(aviso);
    lv_obj_set_style_border_color(aviso, lv_color_hex(COR_ATENCAO), 0);
    lv_obj_set_style_pad_all(aviso, 5, 0);
    lv_obj_t *ra = ui_rotulo(
        aviso,
        "A credencial FTP daqui e SOBRESCRITA pela config que vier do Odoo.\n"
        "Serve ao primeiro boot e a recuperacao em campo.",
        &lv_font_montserrat_16, COR_ATENCAO);
    lv_obj_align(ra, LV_ALIGN_LEFT_MID, 0, 0);

    campos = lv_obj_create(painel_campos);
    lv_obj_set_size(campos, 776, ALT_CAMPOS);
    lv_obj_align(campos, LV_ALIGN_TOP_LEFT, 12, TOPO_CAMPOS - 44);
    lv_obj_set_style_bg_opa(campos, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(campos, 0, 0);
    lv_obj_set_style_pad_all(campos, 0, 0);
    lv_obj_set_style_pad_row(campos, 6, 0);
    lv_obj_set_style_pad_column(campos, 12, 0);
    lv_obj_set_flex_flow(campos, LV_FLEX_FLOW_ROW_WRAP);
    /* Barra sempre visivel, e nao o AUTO por omissao, que so a mostra DURANTE o
     * arrasto: a grelha ja nao cabe no recorte (13 celulas, 7 linhas, 442 px
     * contra 372), e a ultima linha e o "Gravar FTP". Sem afordancia de scroll,
     * quem nao adivinhar que a lista rola nao encontra o botao — e fica sem
     * caminho nenhum para por credencial num coletor de fabrica, que e
     * exactamente o que este ecra existe para resolver. */
    lv_obj_set_scrollbar_mode(campos, LV_SCROLLBAR_MODE_ON);

    ta_ssid = celula(campos, "SSID do WiFi", "rede-tecnica", 0);
    ta_senha_wifi = celula(campos, "Senha do WiFi", "", 1);
    ta_broker = celula(campos, "Broker MQTT (host)", "192.168.1.10", 0);
    ta_porta = celula(campos, "Broker MQTT (porta)", "1883", 0);
    ta_coletor_id = celula(campos, "coletor_id", "COL-TEST-01", 0);
    /* hub_id entra no topico do MQTT junto com o coletor_id. Nao estava no
     * desenho original da tela porque so a T10 lhe deu uso. */
    ta_hub_id = celula(campos, "hub_id", "HUB-A", 0);
    ta_ftp_user = celula(campos, "Utilizador FTP", "hub", 0);
    ta_ftp_senha = celula(campos, "Senha FTP", "", 1);
    lv_textarea_set_max_length(ta_ftp_user, FTP_USER_MAX);
    lv_textarea_set_max_length(ta_ftp_senha, FTP_SENHA_MAX);
    ta_pin_novo = celula(campos, "PIN novo (4 digitos, unico que grava)", "", 1);
    lv_textarea_set_max_length(ta_pin_novo, PIN_DIGITOS);
    lv_textarea_set_accepted_chars(ta_pin_novo, "0123456789");
    /* Ao contrario das senhas de WiFi/FTP, este nao pisca o digito: e o
     * segredo que trava esta propria tela. */
    lv_textarea_set_password_show_time(ta_pin_novo, 0);

    /*
     * Pre-preencher com o que ja esta gravado. TEM de ser depois de TODOS os
     * campos existirem: quando isto estava logo a seguir ao ta_ssid, os campos
     * criados mais abaixo ainda eram NULL, e o lv_textarea_set_text com NULL
     * pendurava a tarefa main no arranque — ecra azul e task watchdog, sem
     * chegar ao MQTT. Nao se via enquanto o NVS estava vazio, porque o `if`
     * nunca entrava; apareceu no primeiro arranque depois de gravar o broker.
     *
     * A senha do WiFi nao volta a aparecer, nem mascarada. Quem a quiser trocar
     * escreve-a de novo.
     */
    nvs_garantir();
    nvs_handle_t h_pre;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &h_pre) == ESP_OK) {
        static const struct {
            const char *chave;
            lv_obj_t **campo;
        } TEXTOS[] = {
            {NVS_CHAVE_SSID, &ta_ssid},
            {NVS_CHAVE_BROKER, &ta_broker},
            {NVS_CHAVE_COLETOR, &ta_coletor_id},
            {NVS_CHAVE_HUB, &ta_hub_id},
            {NVS_CHAVE_FTP_USER, &ta_ftp_user},
        };
        for (size_t i = 0; i < sizeof TEXTOS / sizeof TEXTOS[0]; i++) {
            char lido[64];
            size_t n = sizeof lido;
            if (*TEXTOS[i].campo &&
                nvs_get_str(h_pre, TEXTOS[i].chave, lido, &n) == ESP_OK && lido[0]) {
                lv_textarea_set_text(*TEXTOS[i].campo, lido);
            }
        }
        uint16_t porta = 0;
        if (ta_porta && nvs_get_u16(h_pre, NVS_CHAVE_PORTA, &porta) == ESP_OK && porta) {
            char p[8];
            snprintf(p, sizeof p, "%u", porta);
            lv_textarea_set_text(ta_porta, p);
        }
        nvs_close(h_pre);
    }

    lv_obj_t *linha = lv_obj_create(campos);
    lv_obj_set_size(linha, LARG_CELULA, 58);
    lv_obj_set_style_bg_opa(linha, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(linha, 0, 0);
    lv_obj_set_style_pad_all(linha, 0, 0);
    lv_obj_clear_flag(linha, LV_OBJ_FLAG_SCROLLABLE);
    botao(linha, "Gravar PIN novo", 170, ao_gravar_pin);
    rot_pin_gravado = ui_rotulo(linha, "", &lv_font_montserrat_16, COR_TEXTO_FRACO);
    lv_obj_align(rot_pin_gravado, LV_ALIGN_TOP_LEFT, 0, 38);

    lv_obj_t *linha_wifi = lv_obj_create(campos);
    lv_obj_set_size(linha_wifi, LARG_CELULA, 58);
    lv_obj_set_style_bg_opa(linha_wifi, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(linha_wifi, 0, 0);
    lv_obj_set_style_pad_all(linha_wifi, 0, 0);
    lv_obj_clear_flag(linha_wifi, LV_OBJ_FLAG_SCROLLABLE);
    botao(linha_wifi, "Gravar WiFi", 170, ao_gravar_wifi);
    rot_wifi_gravado = ui_rotulo(linha_wifi, "", &lv_font_montserrat_16, COR_TEXTO_FRACO);
    lv_obj_align(rot_wifi_gravado, LV_ALIGN_TOP_LEFT, 0, 38);

    lv_obj_t *linha_broker = lv_obj_create(campos);
    lv_obj_set_size(linha_broker, LARG_CELULA, 58);
    lv_obj_set_style_bg_opa(linha_broker, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(linha_broker, 0, 0);
    lv_obj_set_style_pad_all(linha_broker, 0, 0);
    lv_obj_clear_flag(linha_broker, LV_OBJ_FLAG_SCROLLABLE);
    botao(linha_broker, "Gravar broker", 170, ao_gravar_broker);
    rot_broker_gravado = ui_rotulo(linha_broker, "", &lv_font_montserrat_16, COR_TEXTO_FRACO);
    lv_obj_align(rot_broker_gravado, LV_ALIGN_TOP_LEFT, 0, 38);

    /* Botao proprio, e nao boleia no "Gravar WiFi": o WiFi aceita rede aberta e
     * o FTP exige senha, portanto uma regra de validacao so podia recusar a
     * outra. Mesmo padrao dos tres de cima, linha a linha. */
    lv_obj_t *linha_ftp = lv_obj_create(campos);
    lv_obj_set_size(linha_ftp, LARG_CELULA, 58);
    lv_obj_set_style_bg_opa(linha_ftp, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(linha_ftp, 0, 0);
    lv_obj_set_style_pad_all(linha_ftp, 0, 0);
    lv_obj_clear_flag(linha_ftp, LV_OBJ_FLAG_SCROLLABLE);
    botao(linha_ftp, "Gravar FTP", 170, ao_gravar_ftp);
    rot_ftp_gravado = ui_rotulo(linha_ftp, "", &lv_font_montserrat_16, COR_TEXTO_FRACO);
    lv_obj_align(rot_ftp_gravado, LV_ALIGN_TOP_LEFT, 0, 38);

    /* Duas linhas, nao quatro: nao sobra nada da grelha — a nota ja comeca ~76
     * px abaixo do fundo do recorte e so se le a rolar (dai a barra de scroll
     * sempre visivel, acima). Cada linha a mais aqui e uma linha a mais de
     * arrasto antes de se chegar ao fim do aviso. */
    lv_obj_t *nota = ui_rotulo(
        campos,
        "Gravam: PIN, WiFi, broker/identidade e FTP.\n"
        "O PIN aplica ja; o resto so no REINICIO seguinte.",
        &lv_font_montserrat_16, COR_ATENCAO);
    lv_obj_set_width(nota, 760);

    teclado = lv_keyboard_create(tela_config);
    lv_obj_set_size(teclado, UI_LARGURA_PAINEL, ALT_TECLADO);
    lv_obj_align(teclado, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_set_style_bg_color(teclado, lv_color_hex(COR_FUNDO), 0);
    lv_obj_set_style_bg_color(teclado, lv_color_hex(COR_SUPERFICIE), LV_PART_ITEMS);
    lv_obj_set_style_text_color(teclado, lv_color_hex(COR_TEXTO), LV_PART_ITEMS);
    lv_obj_set_style_border_color(teclado, lv_color_hex(COR_BORDA), LV_PART_ITEMS);
    lv_obj_add_flag(teclado, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(teclado, ao_fechar_teclado, LV_EVENT_READY, NULL);
    lv_obj_add_event_cb(teclado, ao_fechar_teclado, LV_EVENT_CANCEL, NULL);
}

static void montar_painel_chave(void) {
    /* Tela cheia por cima da fase 2, com o proprio "< Voltar" no mesmo sitio:
     * o dedo nao tem de aprender um segundo sitio para sair. */
    painel_chave = lv_obj_create(tela_config);
    lv_obj_set_size(painel_chave, UI_LARGURA_PAINEL, 480);
    lv_obj_align(painel_chave, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_obj_set_style_bg_color(painel_chave, lv_color_hex(COR_FUNDO), 0);
    lv_obj_set_style_bg_opa(painel_chave, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(painel_chave, 0, 0);
    lv_obj_set_style_radius(painel_chave, 0, 0);
    lv_obj_set_style_pad_all(painel_chave, 0, 0);
    lv_obj_clear_flag(painel_chave, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(painel_chave, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t *v = botao(painel_chave, LV_SYMBOL_LEFT " Voltar", 120, ao_fechar_chave);
    lv_obj_align(v, LV_ALIGN_TOP_LEFT, 12, 6);
    lv_obj_t *tit = ui_rotulo(painel_chave, "CHAVE PUBLICA DO COLETOR",
                              &lv_font_montserrat_20, COR_TEXTO_FRACO);
    lv_obj_align(tit, LV_ALIGN_TOP_LEFT, 148, 12);

    /* Cartao branco por baixo do QR: o quiet zone de um QR tem de ser claro, e
     * um QR escuro sobre o fundo escuro do tema nao e lido por telemovel
     * nenhum. Contraste aqui e requisito funcional, nao estetica. */
    lv_obj_t *moldura = lv_obj_create(painel_chave);
    lv_obj_set_size(moldura, 276, 276);
    lv_obj_align(moldura, LV_ALIGN_LEFT_MID, 30, 10);
    lv_obj_set_style_bg_color(moldura, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(moldura, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(moldura, 0, 0);
    lv_obj_set_style_radius(moldura, 6, 0);
    lv_obj_set_style_pad_all(moldura, 0, 0);
    lv_obj_clear_flag(moldura, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *qr = lv_qrcode_create(moldura);
    lv_qrcode_set_size(qr, 252);
    lv_qrcode_set_dark_color(qr, lv_color_black());
    lv_qrcode_set_light_color(qr, lv_color_white());
    lv_qrcode_update(qr, PEM_EXEMPLO, strlen(PEM_EXEMPLO));
    lv_obj_center(qr);

    lv_obj_t *fp_rot = ui_rotulo(painel_chave, "Fingerprint", &lv_font_montserrat_20,
                                 COR_TEXTO_FRACO);
    lv_obj_align(fp_rot, LV_ALIGN_TOP_LEFT, 340, 90);
    lv_obj_t *fp = ui_rotulo(painel_chave, FINGERPRINT_EXEMPLO,
                             &lv_font_montserrat_28, COR_TEXTO);
    lv_obj_align(fp, LV_ALIGN_TOP_LEFT, 340, 122);

    lv_obj_t *ex = ui_rotulo(
        painel_chave,
        "EXEMPLO: nao e a chave deste coletor. O QR contem um PEM de "
        "demonstracao. A chave real so existe depois do assinador (T7), que "
        "ainda nao foi escrito; nao use este fingerprint para enrolar nada "
        "no Odoo.",
        &lv_font_montserrat_16, COR_ALARME);
    /* Largura fixa + quebra automatica. Com quebras a mao o texto saia pela
     * direita do painel (t8-chave-qr.png): a conta das linhas nao sobrevive a
     * fonte real. */
    lv_obj_set_width(ex, UI_LARGURA_PAINEL - 340 - 16);
    lv_label_set_long_mode(ex, LV_LABEL_LONG_WRAP);
    lv_obj_align(ex, LV_ALIGN_TOP_LEFT, 340, 180);
}

lv_obj_t *ui_config_criar(lv_obj_t *pai) {
    pin_carregar();

    tela_config = lv_obj_create(pai);
    lv_obj_set_size(tela_config, UI_LARGURA_PAINEL, 480);
    lv_obj_align(tela_config, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_obj_set_style_bg_color(tela_config, lv_color_hex(COR_FUNDO), 0);
    lv_obj_set_style_bg_opa(tela_config, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(tela_config, 0, 0);
    lv_obj_set_style_radius(tela_config, 0, 0);
    lv_obj_set_style_pad_all(tela_config, 0, 0);
    lv_obj_clear_flag(tela_config, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(tela_config, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t *v = botao(tela_config, LV_SYMBOL_LEFT " Voltar", 120, ao_tocar_voltar);
    lv_obj_align(v, LV_ALIGN_TOP_LEFT, 12, 6);

    lv_obj_t *tit = ui_rotulo(tela_config, "CONFIGURACAO", &lv_font_montserrat_20,
                              COR_TEXTO_FRACO);
    lv_obj_align(tit, LV_ALIGN_TOP_LEFT, 148, 12);

    bt_chave = botao(tela_config, "Chave publica", 150, ao_tocar_chave);
    lv_obj_align(bt_chave, LV_ALIGN_TOP_RIGHT, -12, 6);

    montar_fase_pin();
    montar_fase_campos();
    montar_painel_chave();
    ir_para_fase_pin();

    return tela_config;
}
