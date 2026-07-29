/*
 * Decide se o buzzer esta ligado num dado instante. Sem hardware, sem FreeRTOS,
 * sem LVGL — so contas sobre o tempo.
 *
 * Isolado assim porque os erros deste modulo NAO SE OUVEM: um trio que vira
 * bipe, um padrao que nao reinicia, a prioridade trocada, um silencio que nunca
 * rearma. O ouvido nao distingue 200 de 250 ms; um teste distingue.
 *
 * Todo o tempo entra em ms como parametro. O modulo nunca le um relogio, o que
 * e o que torna os testes possiveis sem esperar de verdade.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

#define AVISO_MAX_SENSORES 24
#define AVISO_ID 48

/* Politica de silencio, por sensor. Vem da config do Odoo (T11); ate la todo o
 * sensor usa a B. */
typedef enum {
    AVISO_SILENCIO_REARMA = 0, /* B: cala 10 min, depois volta */
    AVISO_SILENCIO_ATE_SAIR,   /* C: cala ate a condicao sair e voltar */
} aviso_politica_t;

#define AVISO_REARME_MS (10U * 60U * 1000U)

void aviso_limpar(void);

/* Falha de sistema: hoje so "sem cartao". Nao se silencia. */
void aviso_sistema(int em_falha);

/* Borda de alarme de um sensor. Chamar sempre, nao so na transicao: o modulo
 * deteccta a borda sozinho, porque e nela que o silencio se rearma. */
void aviso_sensor(const char *sensor_id, int em_alarme, uint32_t agora_ms);

/* Politica daquele sensor. Sensor desconhecido fica registado com ela, para o
 * caso de a config chegar antes do primeiro alarme. */
void aviso_definir_politica(const char *sensor_id, aviso_politica_t politica);

/* O botao. Silencia todos os sensores que estao a tocar agora, cada um segundo
 * a sua politica. Nao toca na falha de sistema. */
void aviso_silenciar(uint32_t agora_ms);

/* 1 = buzzer ligado neste instante. Chamado a 50 ms. */
int aviso_buzzer_ligado(uint32_t agora_ms);

/* Para a UI decidir o rotulo do botao: 1 quando ha falha de sistema activa. */
int aviso_sistema_activo(void);
