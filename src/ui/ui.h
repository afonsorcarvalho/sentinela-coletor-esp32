#pragma once

/*
 * API da UI do coletor. Todas as funcoes sao seguras de chamar de qualquer
 * tarefa: pegam o mutex do LVGL por dentro.
 *
 * Spec: docs/superpowers/specs/2026-07-28-ui-coletor-dashboard-design.md
 */

#include <stdint.h>

#include "esp_lcd_panel_ops.h"

void ui_iniciar(void);

/* Para o componente de captura. Devolve NULL antes de ui_iniciar(). */
esp_lcd_panel_handle_t ui_painel(void);

/* Adaptadores para o screen_dump, que nao conhece o nosso mutex. */
void ui_travar_para_captura(void *ctx);
void ui_destravar_para_captura(void *ctx);

/* `dia` no formato "DD/MM" e `hora` em "HH:MM:SS". A barra superior mostra so a
 * hora; o `dia` existe porque o historico de alarmes carimba episodios que
 * atravessam a meia-noite, e "14:03" sozinho nao distingue ontem de hoje.
 *
 * `sd_ok` a falso escreve "sem cartao" a vermelho em vez do espaco livre: sem
 * isto o `sd_livre_kb` fica a zero na falha e a barra mostra "0 MB", o que se le
 * como cartao CHEIO — o problema oposto. */
void ui_atualizar_status(int wifi_ok, int mqtt_ok, int sd_ok,
                         unsigned long sd_livre_kb,
                         const char *dia, const char *hora);

/* Faixa vermelha no topo, por cima de tudo. Idempotente: chamar com o mesmo
 * estado repetidamente nao faz nada. */
void ui_aviso_sem_cartao(int sem_cartao);

void ui_registrar_sensor(const char *sensor_id, const char *area_id,
                         const char *unidade, int tem_min, double limite_min,
                         int tem_max, double limite_max);

/* Esvazia a lista de sensores. E para quem RE-REGISTA a tabela toda quando a
 * config muda: sem isto, descer de 16 canais para 2 deixava 14 tiles no ecra
 * congelados no ultimo valor que tiveram, indistinguiveis de sensores vivos.
 * Nao mexe na coluna de alarmes — um alarme aceso esconde-se com
 * ui_alarme_esconder(), que quem chama isto tem de fazer ANTES, enquanto ainda
 * sabe os ids antigos. */
void ui_limpar_sensores(void);

/* `status` e o status_leitura do contrato: "ok", "sensor_offline", ...
 * Diferente de "ok" pinta o tile de cinza e congela o ultimo valor. */
void ui_atualizar_leitura(const char *sensor_id, double valor, const char *unidade,
                          const char *status, int em_alarme,
                          int tem_min, double limite_min,
                          int tem_max, double limite_max);

void ui_definir_densidade(int tiles_por_pagina);

/* rotacao_s a 0 desliga o carrossel; esteira_px_s a 0 desliga a esteira. */
void ui_definir_ritmo(unsigned rotacao_s, unsigned retoma_s, unsigned esteira_px_s);

/* Alimentam a coluna de alarmes. Chamar mostrar repetidamente para o mesmo
 * sensor so actualiza o cartao; o salto do carrossel (U7) e a entrada da coluna
 * acontecem apenas na primeira vez. */
void ui_alarme_mostrar(const char *sensor_id, double valor,
                       const char *tipo_violacao, unsigned long segundos);
void ui_alarme_esconder(const char *sensor_id);

/* Carimba a hora de reconhecimento no episodio do historico: o aberto daquele
 * sensor, ou o mais recente ja fechado. A tela de historico so MOSTRA o
 * reconhecimento — quem o regista e quem chama isto. */
void ui_historico_reconhecer(const char *sensor_id);

/* Tela de diagnostico. Uma linha por endereco do barramento; chamar de novo
 * para o mesmo endereco so actualiza a linha. */
void ui_diag_atualizar(uint8_t endereco, int respondendo, unsigned erros_crc,
                       unsigned latencia_ms);

/* `motivo_mqtt` so e lido quando `mqtt_ok` e falso, e tem de distinguir "sem
 * rede" de "auth recusada" (design §5.2): o primeiro e erro de campo, o segundo
 * e erro de cadastro no Odoo. Um "erro" generico manda o tecnico ao sitio errado. */
/* `sd_ok` pela mesma razao que no ui_atualizar_status: sem cartao o
 * `sd_livre_kb` chega a zero e "SD livre: 0 MB" le-se como cartao CHEIO. */
void ui_diag_atualizar_rede(const char *ssid, int rssi, int mqtt_ok,
                            const char *motivo_mqtt, int sd_ok,
                            unsigned long sd_livre_kb,
                            const char *ultimo_selado, int config_versao,
                            const char *fonte_hora);

/*
 * O CS do cartao SD e o EXIO4 do CH422G — o mesmo expansor, e o mesmo byte, que
 * governa o reset do painel, o reset do touch e o backlight. Nao ha aqui um
 * GPIO para o driver do SD usar, e um segundo shadow do byte apagaria o ecra na
 * primeira transaccao. Por isso o armazenamento pede o CS a quem ja e dono do
 * expansor, em vez de falar com ele por fora. `baixo` selecciona o cartao.
 */
void ui_exio_sd_cs(int baixo);

/*
 * Saidas digitais isoladas DO0/DO1 (OC0/OC1 do CH422G, comando 0x23).
 * `indice` 0 ou 1.
 *
 * Vive aqui pela mesma razao que o ui_exio_sd_cs: a UI e dona do CH422G porque
 * e ela que o inicializa no arranque do painel, e o expansor tem de estar de pe
 * antes de qualquer outra coisa. Esta e a porta estreita para quem so precisa de
 * uma saida.
 */
void ui_saida_isolada(int indice, int ligado);

void ui_mock_iniciar(void);
