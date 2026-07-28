#include "ui/ui_historico_dados.h"

#include <stdio.h>
#include <string.h>

static ui_episodio_t anel[UI_HIST_ALARMES];
static size_t n_guardados;  /* <= UI_HIST_ALARMES */
static size_t proximo;      /* onde entra o proximo */
static unsigned long total; /* todos desde o arranque */

void ui_hist_limpar(void) {
    memset(anel, 0, sizeof anel);
    n_guardados = 0;
    proximo = 0;
    total = 0;
}

size_t ui_hist_guardados(void) { return n_guardados; }
unsigned long ui_hist_total(void) { return total; }

const ui_episodio_t *ui_hist_ver(size_t i) {
    if (i >= n_guardados) return NULL;
    /* proximo aponta para a proxima escrita, portanto proximo-1 e o mais
     * recente. Somar UI_HIST_ALARMES antes do modulo evita o underflow do
     * size_t, que daria um indice enorme em vez de dar a volta. */
    size_t idx = (proximo + UI_HIST_ALARMES - 1 - i) % UI_HIST_ALARMES;
    return &anel[idx];
}

/* Devolve o episodio ABERTO daquele sensor, ou NULL.
 * So pode haver um: o ui_hist_abrir guarda-se contra o segundo. */
static ui_episodio_t *aberto_de(const char *sensor_id) {
    for (size_t i = 0; i < n_guardados; i++) {
        ui_episodio_t *e = (ui_episodio_t *)ui_hist_ver(i);
        if (e->hora_saida[0] == '\0' && strcmp(e->sensor_id, sensor_id) == 0) {
            return e;
        }
    }
    return NULL;
}

void ui_hist_abrir(const char *sensor_id, const char *violacao,
                   const char *dia, const char *hora, uint32_t agora_ms) {
    if (!sensor_id || !*sensor_id) return;
    /* O chamador previsto (ui_alarme_mostrar) so chama isto dentro do ramo do
     * alarme NOVO, portanto dispara uma vez por transicao. A guarda nao esta
     * aqui por causa dele: esta para o modulo continuar correcto se alguem
     * mover a chamada para fora desse ramo — onde a esteira passa a cada
     * segundo e um alarme de 20 minutos enchia o anel sozinho — ou juntar um
     * segundo chamador. Nao e codigo morto: e o que torna a ordem das chamadas
     * irrelevante. */
    if (aberto_de(sensor_id)) return;

    ui_episodio_t *e = &anel[proximo];
    memset(e, 0, sizeof *e);
    snprintf(e->sensor_id, sizeof e->sensor_id, "%s", sensor_id);
    /* Comparacao exacta: "acima" e "abaixo" comecam os dois por 'a', portanto
     * qualquer atalho pelo primeiro caractere trocava um pelo outro. E uma
     * violacao desconhecida fica "?" em vez de virar MAX por defeito — um
     * alarme de minimo mostrado como maximo manda o tecnico ao sitio errado. */
    if (violacao && strcmp(violacao, "acima") == 0) {
        snprintf(e->limite, sizeof e->limite, "MAX");
    } else if (violacao && strcmp(violacao, "abaixo") == 0) {
        snprintf(e->limite, sizeof e->limite, "MIN");
    } else {
        snprintf(e->limite, sizeof e->limite, "?");
    }
    /* Mesmo tratamento do ui_hist_fechar, e pela mesma razao: uma celula em
     * branco na tela le-se como "nao ha hora", quando o que aconteceu foi
     * "houve alarme e nao havia relogio". Sao coisas diferentes e so uma delas
     * e verdade. */
    snprintf(e->dia_entrada, sizeof e->dia_entrada, "%s",
             (dia && *dia) ? dia : "--/--");
    snprintf(e->hora_entrada, sizeof e->hora_entrada, "%s",
             (hora && *hora) ? hora : "--:--:--");
    e->entrada_ms = agora_ms;

    proximo = (proximo + 1) % UI_HIST_ALARMES;
    if (n_guardados < UI_HIST_ALARMES) n_guardados++;
    total++;
}

void ui_hist_fechar(const char *sensor_id, const char *hora, uint32_t agora_ms) {
    if (!sensor_id || !*sensor_id) return;
    ui_episodio_t *e = aberto_de(sensor_id);
    /* Sem episodio aberto nao ha nada a fechar. O chamador previsto
     * (ui_alarme_esconder) so chama isto dentro do ramo que encontrou o sensor
     * na lista, portanto dispara uma vez por transicao. A guarda fica na mesma:
     * acontece de facto depois de o anel dar a volta por cima de um episodio
     * que ficou aberto, e mantem o modulo correcto se alguem tirar a chamada de
     * dentro do ramo — onde passaria a cada segundo em que o sensor esta bem —
     * ou juntar um segundo chamador. */
    if (!e) return;
    /* "" e o sentinela de "em curso", portanto uma hora vazia fechava o
     * episodio deixando-o a ler como aberto: bloqueava todos os episodios
     * seguintes daquele sensor pela guarda de idempotencia e mostrava uma
     * duracao a crescer para sempre. O mesmo marcador do relogio antes do
     * primeiro sync serve aqui. */
    snprintf(e->hora_saida, sizeof e->hora_saida, "%s",
             (hora && *hora) ? hora : "--:--:--");
    e->saida_ms = agora_ms;
}

void ui_hist_reconhecer(const char *sensor_id, const char *hora) {
    if (!sensor_id || !*sensor_id) return;
    ui_episodio_t *e = aberto_de(sensor_id);
    if (!e) {
        /* Sem nenhum aberto, carimba o mais recente daquele sensor — que aqui
         * so pode ser um fechado, porque este ramo so corre quando o aberto_de
         * nao encontrou nada.
         *
         * NAO acrescentar um filtro `hora_saida[0] != '\0'` a este loop. Parece
         * mais preciso e parte o caso que interessa: como o ui_hist_abrir nao
         * deixa haver dois episodios abertos do mesmo sensor, o aberto e sempre
         * o mais recente, e um filtro aqui faria o reconhecimento saltar por
         * cima dele para carimbar um episodio velho. O
         * test_reconhecer_prefere_o_aberto_ao_fechado existe para apanhar
         * exactamente essa "melhoria".
         *
         * ui_hist_ver ja devolve do mais recente para o mais antigo. */
        for (size_t i = 0; i < n_guardados; i++) {
            ui_episodio_t *c = (ui_episodio_t *)ui_hist_ver(i);
            if (strcmp(c->sensor_id, sensor_id) == 0) { e = c; break; }
        }
    }
    if (!e) return;
    /* "" e o sentinela de "ninguem reconheceu", portanto uma hora vazia
     * carimbava o episodio deixando-o a ler como por reconhecer: a tela
     * mostrava "--" para um alarme que alguem de facto reconheceu, e o registo
     * de quem respondeu desaparecia sem sinal nenhum. Mesmo marcador do
     * ui_hist_fechar. A garantia nao pode ficar pendurada numa promessa do
     * ui_relogio_hora(), que vive noutro ficheiro e pode devolver NULL numa
     * falha de RTC sem este modulo saber. */
    snprintf(e->hora_reconhecido, sizeof e->hora_reconhecido, "%s",
             (hora && *hora) ? hora : "--:--:--");
}

void ui_hist_duracao(const ui_episodio_t *e, uint32_t agora_ms, char *buf, size_t n) {
    if (!buf || n == 0) return;
    /* Terminar o buffer ANTES de desistir por `e` nulo: quem chama passa
     * ui_hist_ver(linha) direito para o lv_table, e uma linha fora do anel
     * deixaria a pilha por inicializar a ser lida como string. */
    buf[0] = '\0';
    if (!e) return;
    uint32_t fim = (e->hora_saida[0] == '\0') ? agora_ms : e->saida_ms;
    /* Subtraccao sem guard de propositio: em uint32_t e definida modulo 2^32,
     * portanto atravessar a volta do millis() (49,7 dias) da o tempo
     * verdadeiro. Um "se fim < entrada entao zero" pareceria defensivo e era o
     * contrario — transformava a resposta certa em "< 1 min". Mesmo padrao de
     * ui_alarmes.c e ui_detalhe.c. */
    uint32_t seg = (fim - e->entrada_ms) / 1000U;
    unsigned min = (unsigned)(seg / 60U);
    if (min < 1U) {
        snprintf(buf, n, "< 1 min");
    } else if (min < 60U) {
        snprintf(buf, n, "%u min", min);
    } else {
        snprintf(buf, n, "%u h %02u", min / 60U, min % 60U);
    }
}
