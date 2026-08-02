#include <stdio.h>

#include "rede/mqtt_payload.h"

/*
 * %.10g e nao %f: o JSON tem de trazer o numero curto e estavel. Com %f, 74.13
 * sai "74.130000" e -18 sai "-18.000000"; com %.17g sai
 * "74.129999999999995", que e o valor binario exacto mas ilegivel e diferente
 * consoante a plataforma. Dez digitos significativos chegam para qualquer
 * grandeza que um transdutor de 16 bits produza, e cortam a cauda binaria.
 */
static void numero(char *saida, size_t n, double v) {
    snprintf(saida, n, "%.10g", v);
}

/* Devolve 0 se coube, -1 se o snprintf quis escrever mais do que o buffer. */
static int coube(int escritos, size_t n) {
    return (escritos < 0 || (size_t)escritos >= n) ? -1 : 0;
}

int mqtt_montar_telemetria(char *saida, size_t n, const char *timestamp,
                           const char *tipo_medida, double valor, const char *unidade,
                           const char *area_id, const char *status) {
    char v[32];
    numero(v, sizeof v, valor);
    int e = snprintf(saida, n,
                     "{\"timestamp\":\"%s\",\"tipo_medida\":\"%s\",\"valor\":%s,"
                     "\"unidade\":\"%s\",\"area_id\":\"%s\",\"status\":\"%s\"}",
                     timestamp, tipo_medida, v, unidade, area_id, status);
    return coube(e, n);
}

int mqtt_montar_alarme(char *saida, size_t n, const char *sensor_id,
                       const char *timestamp, const char *area_id,
                       const char *tipo_medida, const char *tipo_evento,
                       const char *tipo_violacao, double valor,
                       int tem_min, double lmin, int tem_max, double lmax) {
    char v[32], smin[32], smax[32];
    numero(v, sizeof v, valor);
    if (tem_min) numero(smin, sizeof smin, lmin); else snprintf(smin, sizeof smin, "null");
    if (tem_max) numero(smax, sizeof smax, lmax); else snprintf(smax, sizeof smax, "null");

    int e = snprintf(saida, n,
                     "{\"timestamp\":\"%s\",\"sensor_id\":\"%s\",\"area_id\":\"%s\","
                     "\"tipo_medida\":\"%s\",\"tipo_evento\":\"%s\","
                     "\"tipo_violacao\":\"%s\",\"valor\":%s,"
                     "\"limite_min\":%s,\"limite_max\":%s}",
                     timestamp, sensor_id, area_id, tipo_medida, tipo_evento,
                     tipo_violacao, v, smin, smax);
    return coube(e, n);
}

int mqtt_montar_status(char *saida, size_t n, unsigned config_version_aplicada,
                       unsigned long uptime_s, unsigned long sd_livre_kb, int rssi,
                       unsigned long heap_int_min_b, unsigned long heap_dma_min_b) {
    int e = snprintf(saida, n,
                     "{\"estado\":\"online\",\"config_version_aplicada\":%u,"
                     "\"uptime_s\":%lu,\"sd_livre_kb\":%lu,\"rssi\":%d,"
                     "\"heap_int_min_b\":%lu,\"heap_dma_min_b\":%lu}",
                     config_version_aplicada, uptime_s, sd_livre_kb, rssi,
                     heap_int_min_b, heap_dma_min_b);
    return coube(e, n);
}
