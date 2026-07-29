#ifndef CONTRATO_FORMATO_H
#define CONTRATO_FORMATO_H

#include <stddef.h>

#define COLUNAS_LEITURAS "seq|timestamp|sensor_id|area_id|tipo_medida|valor|unidade|" \
                         "protocolo_origem|status_leitura|cert_ver|cal_ganho|cal_offset|hash|sig"
#define COLUNAS_ALARMES  "seq|timestamp|sensor_id|area_id|tipo_medida|tipo_evento|" \
                         "tipo_violacao|valor|limite_min_vigente|limite_max_vigente|hash|sig"

int  formato_identificador_valido(const char *valor);
int  formato_montar_cabecalho(char *saida, size_t max, const char *tipo_arquivo,
                              const char *coletor_id, const char *hub_id,
                              const char *fingerprint, const char *data_referencia,
                              const char *timezone_offset, const char *firmware_version,
                              const char *cliente_id, const char *site_id);
void formato_hash_seed(const char *cabecalho_canonico, char saida[65]);

#endif
