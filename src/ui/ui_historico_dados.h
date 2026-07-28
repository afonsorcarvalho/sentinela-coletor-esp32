/*
 * Anel de episodios de alarme. Sem LVGL, sem estado de tela — so dados.
 * Isolado assim porque e onde vivem os erros de fronteira (anel a dar a volta,
 * episodio aberto que nunca fecha, reconhecer um sensor que nunca alarmou), e
 * esses testam-se no host.
 *
 * Um EPISODIO e um par entrada/saida. O arquivo do SD guarda uma linha por
 * TRANSICAO; a tela quer uma linha por episodio. A conversao e aqui.
 *
 * Sem trava propria: chamar sempre sob ui_lock().
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

#define UI_HIST_ALARMES 50
/* Um id de 48 ou mais caracteres entra truncado e deixa de casar com ele
 * proprio na comparacao, o que desliga a guarda de idempotencia em silencio.
 * O limite e o mesmo de ui_interno.h, portanto nada na UI o atinge hoje. */
#define UI_HIST_ID 48
#define UI_HIST_HORA 9 /* "14:03:07" + NUL */
#define UI_HIST_DIA 6  /* "28/07" + NUL */

typedef struct {
    char sensor_id[UI_HIST_ID];
    char limite[4];                      /* "MAX" / "MIN" / "?" */
    char dia_entrada[UI_HIST_DIA];
    char hora_entrada[UI_HIST_HORA];
    char hora_saida[UI_HIST_HORA];       /* "" enquanto em curso */
    char hora_reconhecido[UI_HIST_HORA]; /* "" se ninguem reconheceu */
    uint32_t entrada_ms, saida_ms;
} ui_episodio_t;

void ui_hist_limpar(void);

/* Abre um episodio. Idempotente por sensor: com um episodio ja aberto para
 * aquele sensor, nao faz nada. `violacao` e a string da esteira ("acima" /
 * "abaixo"); qualquer outra coisa grava "?" em vez de adivinhar. */
void ui_hist_abrir(const char *sensor_id, const char *violacao,
                   const char *dia, const char *hora, uint32_t agora_ms);

/* Fecha o episodio aberto do sensor. Sem episodio aberto, nao faz nada. */
void ui_hist_fechar(const char *sensor_id, const char *hora, uint32_t agora_ms);

/* Carimba o episodio aberto do sensor; sem nenhum aberto, o mais recente ja
 * fechado. Sensor sem episodio nenhum: nao faz nada. */
void ui_hist_reconhecer(const char *sensor_id, const char *hora);

size_t ui_hist_guardados(void);    /* <= UI_HIST_ALARMES */
/* Todos os episodios desde o arranque, incluindo os que o anel ja descartou —
 * e a diferenca para o ui_hist_guardados() que deixa o rodape dizer "50 de 137"
 * em vez de calar o que deitou fora. So decresce no ui_hist_limpar(). */
unsigned long ui_hist_total(void);

/* i = 0 e o MAIS RECENTE. NULL se i >= ui_hist_guardados(). */
const ui_episodio_t *ui_hist_ver(size_t i);

/* "< 1 min" / "18 min" / "2 h 05". Em curso conta ate `agora_ms`. */
void ui_hist_duracao(const ui_episodio_t *e, uint32_t agora_ms, char *buf, size_t n);
