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

int mqtt_montar_status(char *saida, size_t n, unsigned config_version_aplicada,
                       unsigned long uptime_s, unsigned long sd_livre_kb, int rssi);

#endif
