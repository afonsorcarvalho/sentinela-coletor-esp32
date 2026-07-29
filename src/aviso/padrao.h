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
 *
 * TAREFAS. Nao ha trava aqui dentro; a divisao e por tarefa:
 *   aviso_sensor, aviso_sistema  — tarefa de recolha
 *   aviso_silenciar              — tarefa do LVGL, do callback do toque
 *   aviso_buzzer_ligado          — tarefa do buzzer, a 50 ms, EXACTAMENTE uma
 *                                  vez por tick e so a partir dela
 *   aviso_sistema_activo         — leitura solta, so serve para um rotulo
 *
 * O aviso_silenciar publica o prazo ANTES do flag de proposito: um leitor
 * apanhado a meio ve ou o flag velho (o silencio entra um tick mais tarde,
 * inofensivo) ou o flag novo ja com o prazo certo. A ordem inversa deixava-o ver
 * o flag novo com o prazo velho — prazo vencido, silencio cancelado no mesmo
 * tick, a tecla premida desaparecia sem rasto.
 * ponytail: e uma mitigacao, nao uma garantia. Sao dois nucleos sem barreiras e
 * o compilador pode reordenar as duas escritas. Se isto alguma vez morder a
 * serio, a correccao e uma trava a volta do modulo, nao mais ordem.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

/* Tecto deliberado, igual ao UI_MAX_SENSORES: um sensor que nao cabe na tela
 * tambem nao precisa de buzzer. O coletor real tem 2 canais, portanto sobra
 * folga de uma ordem de grandeza — o 25.o sensor cai em silencio e ninguem lhe
 * chega sem primeiro alargar a UI. */
#define AVISO_MAX_SENSORES 24
/* Ids mais compridos do que isto entram truncados e passam a casar pelo
 * prefixo: dois sensores que so difiram depois do 47.o caractere viram um so.
 * E o mesmo compromisso do UI_HIST_ID e assenta na mesma convencao — os ids sao
 * curtos ("CAM-01", "AMB-02"). A alternativa e pior: comparar a string toda
 * contra uma entrada truncada nunca casa, cada chamada criava uma entrada nova
 * ate encher as 24 e a partir dai o modulo ficava surdo para todos. Quem trouxer
 * ids longos da config do Odoo tem de rever este limite. */
#define AVISO_ID 48

/* Politica de silencio, por sensor. Vem da config do Odoo (T11); ate la todo o
 * sensor usa a B. */
typedef enum {
    AVISO_SILENCIO_REARMA = 0, /* B: cala 10 min, depois volta */
    AVISO_SILENCIO_ATE_SAIR,   /* C: cala ate a condicao sair e voltar */
} aviso_politica_t;

#define AVISO_REARME_MS (10U * 60U * 1000U)

void aviso_limpar(void);

/* Falha de sistema: hoje so "sem cartao". Nao se silencia.
 * O `agora_ms` ancora o trio na borda 0->1, tal como a origem do sensor: entrar
 * na falha a meio de um ciclo com o relogio cru cortava o primeiro bipe, e um
 * chirp solitario le-se como buzzer avariado, nao como falha de sistema. */
void aviso_sistema(int em_falha, uint32_t agora_ms);

/* Borda de alarme de um sensor. Chamar sempre, nao so na transicao: o modulo
 * detecta a borda sozinho, porque e nela que o silencio se rearma. Sem
 * timestamp — a borda nao precisa de saber as horas. */
void aviso_sensor(const char *sensor_id, int em_alarme);

/* Politica daquele sensor. Sensor desconhecido fica registado com ela, para o
 * caso de a config chegar antes do primeiro alarme. */
void aviso_definir_politica(const char *sensor_id, aviso_politica_t politica);

/* O botao. Silencia todos os sensores que estao a tocar agora, cada um segundo
 * a sua politica. Nao toca na falha de sistema. */
void aviso_silenciar(uint32_t agora_ms);

/* 1 = buzzer ligado neste instante. Chamado a 50 ms.
 *
 * NAO e uma consulta, apesar do nome: avanca estado. Fixa a origem do padrao do
 * sensor, rearma os silencios de politica B com o prazo cumprido, e lembra se
 * havia som. Chamar uma segunda vez no mesmo tick — para acender um indicador na
 * tela, por exemplo — re-ancora o padrao e rearma silencios. UMA vez por tick,
 * de UMA tarefa. Para a tela, usar aviso_sistema_activo() ou guardar o valor
 * devolvido a esta. */
int aviso_buzzer_ligado(uint32_t agora_ms);

/* Para a UI decidir o rotulo do botao: 1 quando ha falha de sistema activa. */
int aviso_sistema_activo(void);
