#include <stdio.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "nvs.h"
#include "app/coleta.h"
#include "app/motivo_reset.h"
#include "armazenamento/sd.h"
#include "aviso/buzzer.h"
#include "aviso/padrao.h"
#include "crypto/assinador.h"
#include "rede/config_agente.h"
#include "rede/ftpd.h"
#include "rede/mqtt_cliente.h"
#include "rede/relogio.h"
#include "rede/wifi.h"
#include "screen_dump.h"
#include "touch_inject.h"
#include "ui/ui.h"

static const char *TAG = "coletor";

/* Declarado em src/ui/ui_interno.h, que e privado dos ui_*.c e arrasta o
 * lvgl.h atras. O injector de toque precisa dele para congelar o carrossel
 * durante um arrasto sintetico, tal como o ler_toque do GT911 faz. */
void ui_marcar_toque(void);

/* Nos testes de alvo (test/test_target_*) quem define o app_main e o proprio
 * teste. O env:coletor precisa de test_build_src = yes para o src/ entrar no
 * link — sem isto, os dois app_main colidem e nada compila. */
#if !defined(UNIT_TEST) && !defined(PIO_UNIT_TESTING)

/* Mesmo padrao do wifi.c:66 — namespace "coletor", chave a chave, e nada se
 * apaga no ramo de erro (este namespace guarda a chave privada EC).
 *
 * A senha nao tem omissao nenhuma de proposito: um coletor por provisionar fica
 * sem servidor de ficheiros, e nao com um servidor aberto. Quem decide isso e o
 * ftpd_iniciar, que recusa arrancar com a senha vazia. */
static void ftp_credenciais(char *user, size_t un, char *senha, size_t sn) {
    snprintf(user, un, "hub");
    senha[0] = '\0';

    nvs_handle_t h;
    if (nvs_open("coletor", NVS_READONLY, &h) != ESP_OK) return;
    size_t n = un;
    if (nvs_get_str(h, "ftp_user", user, &n) != ESP_OK || !user[0]) {
        snprintf(user, un, "hub");
    }
    n = sn;
    if (nvs_get_str(h, "ftp_senha", senha, &n) != ESP_OK) senha[0] = '\0';
    nvs_close(h);
}

void app_main(void) {
    ui_iniciar();

    /* Depois do ui_iniciar(), que e quem cria o barramento I2C e o expansor onde
     * mora o CS do cartao. Antes disso nao ha como seleccionar o SD. */
    if (armazenamento_montar_sd() == 0) {
        unsigned long livre = 0, total = 0;
        armazenamento_espaco_kb(&livre, &total);
        ESP_LOGI(TAG, "SD: %lu KB livres de %lu KB", livre, total);
        /*
         * Uma linha por arranque. Serve de prova de que o append chega mesmo ao
         * cartao, e de historico de reinicios quando o coletor estiver em campo.
         *
         * Ate 2026-08-02 eram 56 linhas IDENTICAS de "coletor arrancou": nao
         * diziam quando, nem porque, nem distinguiam um POWERON de um panico.
         * Depois do congelamento de 28 minutos desse dia, o que faltava a este
         * arquivo era exatamente a coluna do motivo — com o watchdog a reiniciar
         * a placa, e ela que diz TASK_WDT em vez de deixar silencio.
         *
         * A HORA quase nunca vai estar aqui, e esta certo assim: esta linha corre
         * ANTES do wifi_iniciar()/relogio_iniciar() la em baixo, esta placa nao
         * tem RTC com bateria (relogio.h) e o NTP so responde segundos depois.
         * Por isso o mesmo recurso do eventos.c — hora se houver, `uptime=` se
         * nao houver — que da o `ms=684` do boot.log do projeto irmao. Mover a
         * escrita para depois do NTP nao resolvia (ele e assincrono) e atrasava a
         * prova de que o cartao aceita escrita.
         *
         * Separador ` | ` igual ao do eventos.log: dois arquivos no mesmo cartao,
         * uma so forma de os partir em colunas.
         */
        char quando[40];
        if (relogio_iso8601(quando, sizeof quando) != 0) {
            snprintf(quando, sizeof quando, "uptime=%lldms",
                     (long long)(esp_timer_get_time() / 1000));
        }
        int motivo = (int)esp_reset_reason();
        char linha[96];
        /* O NUMERO ao lado do nome, e nao so o nome: um motivo que o IDF
         * acrescente amanha sai como "?" e sem o numero nao havia como o
         * identificar a partir do cartao. Mesma forma do `POWERON(1)` do
         * FITADIGITAL. */
        snprintf(linha, sizeof linha, "%s | coletor arrancou | reset=%s(%d)",
                 quando, motivo_reset_nome(motivo), motivo);
        armazenamento_anexar_linha(SD_PONTO_MONTAGEM "/arranques.txt", linha);
        ESP_LOGI(TAG, "arranque: reset=%s(%d)", motivo_reset_nome(motivo), motivo);
    } else {
        ESP_LOGW(TAG, "sem cartao SD: as leituras nao serao gravadas");
    }

    /*
     * UMA VEZ, no arranque, antes de qualquer tarefa que assine (assinador.h) —
     * e a coleta passou a ser uma delas. E esta chamada que cria a trava que
     * protege as outras tres funcoes do modulo; sem ela devolvem todas -1 e
     * nenhum arquivo diario chega a ser criado, porque o cabecalho ja precisa
     * do fingerprint e do hdr_sig.
     */
    int r_ass = assinador_iniciar();
    if (r_ass == ASSINADOR_ERRO_IDENTIDADE_PERDIDA) {
        /* Ja existiu uma chave e nao carrega. Nao se gera outra por cima: isso
         * apagava o ultimo vestigio da identidade e deixava sem prova tudo o que
         * este aparelho ja assinou. Fica a vigiar, sem selar nada. */
        ESP_LOGE(TAG, "IDENTIDADE PERDIDA: ha marca de chave mas ela nao carrega. "
                      "Nao se gera outra. Re-enrolar o coletor no Odoo.");
    } else if (r_ass != 0) {
        ESP_LOGE(TAG, "assinador nao arrancou (%d): sem arquivo assinado", r_ass);
    }

    /* ANTES do mqtt_iniciar: a config e retida, portanto o broker entrega-a no
     * instante da subscricao. Registar o callback depois seria perder a unica
     * entrega que ha ate o Odoo republicar. */
    config_agente_iniciar();

    /* Rede e hora antes da coleta, mas sem a bloquear: se o AP estiver em baixo
     * o coletor tem de arrancar e medir na mesma. O que nao pode acontecer e
     * gravar prova sem hora, e disso trata o relogio_valido(). */
    if (wifi_iniciar() == 0) {
        relogio_iniciar();
        /* O cliente MQTT arranca aqui e liga-se sozinho quando houver IP; nao
         * espera pelo WiFi de proposito, para nao atrasar o arranque da coleta. */
        mqtt_iniciar();

        /* Depois do WiFi (precisa da pilha IP) e depois da montagem do SD, que e
         * o que ele serve. Sem WiFi nao ha a quem servir, portanto fica dentro
         * deste ramo. Senha vazia no NVS: o ftpd_iniciar recusa e di-lo no log. */
        char ftp_user[33], ftp_senha[65];
        ftp_credenciais(ftp_user, sizeof ftp_user, ftp_senha, sizeof ftp_senha);
        if (ftpd_iniciar(21, ftp_user, ftp_senha) != 0) {
            /* Nao e fatal — o coletor mede e assina na mesma, so nao entrega. O
             * que nao pode e passar despercebido: sem isto o Hub ficava a
             * receber recusas de ligacao sem nada do lado de ca a dize-lo. */
            ESP_LOGW(TAG, "servidor FTP em baixo: o Hub nao vai conseguir puxar "
                          "o arquivo deste coletor");
        }
    }

    /* Estado inicial do aviso, antes de a primeira sonda correr: sem isto o
     * ecra so diria a verdade cinco segundos depois do arranque. */
    ui_aviso_sem_cartao(!armazenamento_montado());
    aviso_sistema(!armazenamento_montado(), (uint32_t)(esp_timer_get_time() / 1000));
    buzzer_iniciar();

    coleta_iniciar();

    screen_dump_cfg_t sd = {
        .painel = ui_painel(),
        .largura = 800,
        .altura = 480,
        .travar = ui_travar_para_captura,
        .destravar = ui_destravar_para_captura,
    };
    ESP_ERROR_CHECK(screen_dump_iniciar(&sd));

    /* Antes do screen_dump_servir(): o dispatcher passa TAP/LONG/DRAG ao
     * injector, e ele tem de existir quando o primeiro comando chegar. */
    touch_inject_cfg_t ti = {
        .largura = 800,
        .altura = 480,
        .travar = ui_travar_para_captura,
        .destravar = ui_destravar_para_captura,
        .ao_tocar = ui_marcar_toque,
    };
    ESP_ERROR_CHECK(touch_inject_iniciar(&ti));

    screen_dump_servir();

    while (1) {
        /* ESP_LOGI e nao printf: o screen_dump cala os logs durante a
         * transmissao pelo filtro global de esp_log_set_vprintf, e um printf
         * directo passa-lhe ao lado — cairia no meio dos 768 000 bytes
         * binarios e deslocava a imagem toda. */
        ESP_LOGI(TAG, "vivo");
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}

#endif /* !UNIT_TEST && !PIO_UNIT_TESTING */
