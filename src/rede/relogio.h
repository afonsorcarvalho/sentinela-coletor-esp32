#ifndef REDE_RELOGIO_H
#define REDE_RELOGIO_H

#include <stddef.h>

/*
 * Hora do coletor. O contrato exige timestamps ISO-8601 com offset, segundos e
 * sem fraccao ("2026-07-27T08:00:00-03:00"), e a cadeia de hash do dia depende
 * de saber onde o dia acaba. Sem hora fidedigna nao se grava prova nenhuma.
 *
 * A placa nao tem RTC com bateria neste modelo, portanto a unica fonte e o NTP.
 * Ate ele responder, `relogio_valido()` e falso e quem grava tem de recusar-se
 * a inventar um instante.
 */

/* Arranca o SNTP. Nao bloqueia; a hora chega quando chegar. */
void relogio_iniciar(void);

/*
 * Falso ate haver uma hora que passe no teste de sanidade. O teste e simples e
 * util: qualquer instante anterior a 2025 e o relogio por sincronizar, nao uma
 * data real — o ESP32 arranca em 1970.
 */
int relogio_valido(void);

/* "2026-07-27T08:00:00-03:00". Devolve 0 em sucesso, -1 se ainda nao ha hora. */
int relogio_iso8601(char *saida, size_t n);

/* "14:32:07" para a barra de estado, ou "--:--:--" enquanto nao houver hora. */
void relogio_hora_curta(char *saida, size_t n);

/* "28/07" para o historico de alarmes, que carimba episodios a atravessar a
 * meia-noite — "14:03" sozinho nao distingue ontem de hoje. "--/--" sem hora. */
void relogio_dia_curto(char *saida, size_t n);

/* "AAAA-MM-DD", o nome do dia a que o ficheiro pertence. -1 se nao ha hora. */
int relogio_data(char *saida, size_t n);

/* "NTP" ou "sem hora" — a tela de diagnostico tem de dizer qual e a fonte. */
const char *relogio_fonte(void);

#endif
