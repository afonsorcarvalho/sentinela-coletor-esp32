#ifndef REDE_MQTT_PAYLOAD_H
#define REDE_MQTT_PAYLOAD_H

#include <stddef.h>

/*
 * Montagem dos payloads JSON publicados no MQTT.
 *
 * Vive separado do cliente porque nao depende de rede nenhuma: assim testa-se
 * no host em segundos, em vez de exigir uma gravacao para verificar uma virgula.
 *
 * As chaves sao CONTRATO — a API e a SPA de monitorizacao ja as consomem, e
 * renomear uma aqui parte o lado de la em silencio. Referencia:
 * hub/publicador_mqtt.py no repositorio odoo_sentinela.
 *
 * Todas devolvem 0 em sucesso e -1 se nao couberem no buffer. Nunca truncam:
 * meio JSON e pior do que nenhum, porque do outro lado da erro de parse em vez
 * de ausencia.
 */

#define MQTT_PAYLOAD_LWT "{\"estado\":\"offline\"}"

int mqtt_montar_telemetria(char *saida, size_t n, const char *timestamp,
                           const char *tipo_medida, double valor, const char *unidade,
                           const char *area_id, const char *status);

/* `tem_min`/`tem_max` a 0 escrevem `null`. Zero e um limite legitimo, portanto
 * um 0 nao pode significar "sem limite". */
int mqtt_montar_alarme(char *saida, size_t n, const char *sensor_id,
                       const char *timestamp, const char *area_id,
                       const char *tipo_medida, const char *tipo_evento,
                       const char *tipo_violacao, double valor,
                       int tem_min, double lmin, int tem_max, double lmax);

/*
 * `heap_int_min_b` e `heap_dma_min_b` sao os MINIMOS desde o arranque (o que o
 * heap_caps_get_minimum_free_size devolve), em bytes.
 *
 * SO OS DOIS MINIMOS, e nao os quatro numeros que o batimento imprime no
 * serial. O minimo e monotono: cada amostra ja carrega a pior hora que a placa
 * viveu, e a serie dos minimos ao longo de 38 h E a curva da degradacao. O
 * livre do momento nao serve para isto — amostrado de 30 em 30 s, sobe e desce
 * com o que estiver alocado no instante, e uma amostra so (que e tudo o que um
 * payload RETIDO guarda) nao diz nada. Cada chave nova aqui e contrato: o
 * hub/publicador_mqtt.py e a SPA passam a ter de a aceitar para sempre, e uma
 * chave que ninguem le cobra esse preco sem pagar nada de volta. Os quatro
 * numeros continuam a existir onde nao custam contrato nenhum: na linha
 * periodica do eventos.log, no cartao.
 *
 * Em BYTES e nao em kB como o sd_livre_kb ao lado: os minimos que interessam
 * sao da ordem das centenas de bytes (91 B de DMA, na bancada de 2026-07-31).
 * Em kB isso e 0, e a degradacao inteira acontecia dentro do arredondamento.
 *
 * Teto conhecido: o minimo satura. Um pico unico na hora 3 deixa o numero baixo
 * e parado nas 35 h seguintes, e dai em diante ele nao distingue mais nada. Se
 * o proximo soak mostrar esse patamar, e ai que se acrescenta o livre — nao
 * antes, e nao "por seguranca".
 */
int mqtt_montar_status(char *saida, size_t n, unsigned config_version_aplicada,
                       unsigned long uptime_s, unsigned long sd_livre_kb, int rssi,
                       unsigned long heap_int_min_b, unsigned long heap_dma_min_b);

#endif
