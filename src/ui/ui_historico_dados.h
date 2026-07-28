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
 * O que faz isto seguro nao e o tamanho ser igual ao de ui_interno.h — os dois
 * truncam, portanto falhariam juntos em vez de se protegerem. E os ids dos
 * sensores serem curtos por convencao ("CAM-01", "AMB-02"). Quem introduzir
 * ids longos tem de rever este limite. */
#define UI_HIST_ID 48
#define UI_HIST_HORA 9   /* "14:03:07" + NUL */
#define UI_HIST_DIA 6    /* "28/07" + NUL */
#define UI_HIST_LIMITE 4 /* "MAX" + NUL */

/* INVARIANTE: hora_saida e o UNICO marcador de episodio em curso — "" quer
 * dizer aberto. O saida_ms nao marca nada: um episodio fechado exactamente ao
 * ms 0 tem saida_ms == 0 como um aberto. Fechar sem relogio escreve um
 * marcador ("--:--:--") em vez de deixar vazio, precisamente para nao criar um
 * zombie que se le como aberto. Quem escrever aqui de fora — o leitor do
 * arquivo do SD, por exemplo — tem de respeitar isto: preencher saida_ms e
 * deixar hora_saida vazia recria um bug ja corrigido uma vez. */
typedef struct {
    char sensor_id[UI_HIST_ID];
    char limite[UI_HIST_LIMITE];         /* "MAX" / "MIN" / "?" */
    char dia_entrada[UI_HIST_DIA];
    char hora_entrada[UI_HIST_HORA];
    char hora_saida[UI_HIST_HORA];       /* "" enquanto em curso */
    char hora_reconhecido[UI_HIST_HORA]; /* "" se ninguem reconheceu */
    uint32_t entrada_ms, saida_ms;
} ui_episodio_t;

void ui_hist_limpar(void);

/* Abre um episodio. Idempotente por sensor: com um episodio ja aberto para
 * aquele sensor, nao faz nada. `violacao` e a string da esteira ("acima" /
 * "abaixo"); qualquer outra coisa grava "?" em vez de adivinhar.
 * `dia` e `hora` em falta ficam marcados ("--/--", "--:--:--"), nunca vazios:
 * a tela tem de mostrar "hora desconhecida", nao uma celula em branco. */
void ui_hist_abrir(const char *sensor_id, const char *violacao,
                   const char *dia, const char *hora, uint32_t agora_ms);

/* Fecha o episodio aberto do sensor. Sem episodio aberto, nao faz nada.
 * `hora` em falta fecha na mesma, com marcador — ver o INVARIANTE acima. */
void ui_hist_fechar(const char *sensor_id, const char *hora, uint32_t agora_ms);

/* Carimba o episodio aberto do sensor; sem nenhum aberto, o mais recente ja
 * fechado. Sensor sem episodio nenhum: nao faz nada. `hora` em falta carimba
 * com marcador — reconhecido sem relogio continua a ser reconhecido.
 *
 * ULTIMO reconhecimento ganha: chamar duas vezes sobrepoe o carimbo anterior.
 * E uma escolha por decidir, nao uma garantia — para uma trilha de auditoria o
 * numero que interessa e o PRIMEIRO reconhecimento (o tempo de resposta), o
 * que pediria o contrario. Fica assim ate o desenho do nivel regulado dizer o
 * que quer, porque hoje nao ha chamador nenhum para desiludir. */
void ui_hist_reconhecer(const char *sensor_id, const char *hora);

size_t ui_hist_guardados(void);    /* <= UI_HIST_ALARMES */
/* Todos os episodios desde o arranque, incluindo os que o anel ja descartou —
 * e a diferenca para o ui_hist_guardados() que deixa o rodape dizer "50 de 137"
 * em vez de calar o que deitou fora. So decresce no ui_hist_limpar(). */
unsigned long ui_hist_total(void);

/* i = 0 e o MAIS RECENTE. NULL se i >= ui_hist_guardados().
 *
 * O ponteiro aponta para DENTRO do anel e so e valido enquanto a trava estiver
 * tomada: o ui_hist_abrir reescreve a posicao por cima, portanto um ponteiro
 * guardado entre um ui_unlock() e o proximo ui_lock() pode voltar a apontar
 * para o episodio de outro sensor — mesma morada, struct valida, dados
 * errados, sem crash nem NULL para avisar. Copiar o que for preciso.
 * (O ui_detalhe.c guarda um `static ui_sensor_t *` entre frames; aqui esse
 * padrao nao serve.) */
const ui_episodio_t *ui_hist_ver(size_t i);

/* "< 1 min" / "18 min" / "2 h 05". Em curso conta ate `agora_ms`. */
void ui_hist_duracao(const ui_episodio_t *e, uint32_t agora_ms, char *buf, size_t n);
