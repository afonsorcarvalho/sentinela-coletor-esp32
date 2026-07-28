#ifndef MEDICAO_LEITOR_H
#define MEDICAO_LEITOR_H

#include <stddef.h>
#include <stdint.h>

#include "medicao/filtro.h"

/*
 * Leitura do barramento RS-485: transaccao Modbus, conversao para grandeza de
 * engenharia e gate de plausibilidade. Nao sabe nada de ecra, ficheiro ou MQTT
 * — devolve `leitura_t` e quem chama decide o que fazer com ela.
 */

/*
 * Um canal fisico de um dispositivo. `canal` e 1-based (CH1 = registo 0).
 * Os campos de calibracao sao o snapshot que vai gravado em cada linha, e por
 * isso vivem aqui e nao numa tabela a parte: a linha tem de ser auto-descritivel.
 */
typedef struct {
    char sensor_id[48];
    char area_id[48];
    char tipo_medida[32];
    char unidade[16];
    char protocolo_origem[16];
    uint8_t canal;
    int tem_map;
    double map_in[2], map_out[2];
    int tem_faixa_min, tem_faixa_max;
    double faixa_min, faixa_max;   /* faixa fisica -> "suspeito" */
    double alpha;                  /* 0 desliga o EWMA */
    ewma_t ewma;
    int cert_ver;
    double cal_ganho, cal_offset;
    int tem_min, tem_max;
    double limite_min, limite_max; /* limiar de alarme */
} canal_cfg_t;

/* `status` aponta para string estatica ("ok", "suspeito", "sensor_offline"). */
typedef struct {
    double valor;
    const char *status;
} leitura_t;

/*
 * `de_re` a -1 quando o transceptor chaveia sozinho, que e o caso desta placa
 * (docs/HARDWARE.md §7). Passar um GPIO aqui liga o modo half-duplex por RTS.
 */
int leitor_iniciar(int uart_num, int tx, int rx, int de_re, int baud,
                   char paridade, int stop_bits);

/*
 * Le todos os canais de um dispositivo numa transaccao. Devolve 0 em sucesso;
 * em timeout ou CRC preenche TODAS as saidas com status "sensor_offline" e
 * devolve -1 — o chamador nao precisa de tratar o caso parcial, que nao existe:
 * ou o frame veio inteiro e com CRC bom, ou nao veio nada.
 */
int leitor_ler_dispositivo(uint8_t endereco, canal_cfg_t *canais, size_t n_canais,
                           leitura_t *saida);

/*
 * Sonda crua de bring-up: manda um pedido com a funcao indicada e devolve os
 * bytes que voltarem, sem os interpretar. Existe por causa de uma propriedade
 * util do N4AIB16 — FC03 e documentado como devolvendo excepcao 0x02 — o que da
 * um pedido cuja resposta CERTA e um frame de erro. Receber esse frame prova
 * que a transmissao e a recepcao funcionam, e separa "o modulo ignora-nos" de
 * "nao ouvimos o modulo". Devolve o numero de bytes recebidos.
 */
int leitor_sondar(uint8_t endereco, uint8_t funcao, uint16_t reg, uint16_t qtd,
                  uint8_t *buf, size_t max, int timeout_ms);

/* Contadores por endereco, para a tela de diagnostico. `latencia_ms` e a da
 * ultima transaccao boa. Enderecos nunca lidos devolvem respondendo=0. */
void leitor_estatistica(uint8_t endereco, int *respondendo, unsigned *erros,
                        unsigned *latencia_ms);

#endif
