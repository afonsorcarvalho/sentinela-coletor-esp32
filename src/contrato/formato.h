#ifndef CONTRATO_FORMATO_H
#define CONTRATO_FORMATO_H

#include <stddef.h>

/*
 * Lado C do contrato/formato.py no repositorio odoo_sentinela.
 *
 * As strings que estas funcoes emitem SAO o contrato: e sobre os bytes exatos
 * do cabecalho e das linhas que a cadeia de hash SHA-256 e assinada, e e
 * contra esses mesmos bytes que o servidor valida. Reformatar uma linha,
 * mudar um espaco ou trocar a ordem de um campo nao da erro de compilacao —
 * da um ficheiro que o servidor rejeita em silencio, ou pior, que passa e
 * quebra a cadeia de outro dia. Qualquer mudanca aqui tem de vir acompanhada
 * da mudanca equivalente no formato.py, nunca so de um lado.
 */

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

/* Monta a linha de leitura sem o campo `sig` (assinatura fica para outra
 * task) e encadeia o hash com o da linha anterior. Devolve o comprimento
 * escrito, ou -1 se sensor_id/area_id forem invalidos (ver
 * formato_identificador_valido) OU se `saida` for curto demais — ver o
 * comentario em formato.c sobre so estes dois campos serem verificados. */
int formato_linha_leitura(char *saida, size_t max, const char *hash_anterior,
                          unsigned seq, const char *timestamp, const char *sensor_id,
                          const char *area_id, const char *tipo_medida, double valor,
                          const char *unidade, const char *protocolo_origem,
                          const char *status_leitura, int cert_ver,
                          double cal_ganho, double cal_offset, char novo_hash[65]);

/* Monta a linha de alarme sem o campo `sig` e encadeia o hash com o da linha
 * anterior. `tem_min`/`tem_max` a zero escrevem o travessao "\xE2\x80\x94"
 * (U+2014) no lugar do limite, tal como o `None` do Python. Mesmas regras de
 * validacao e do mesmo -1 sem escrita de formato_linha_leitura — ver o
 * comentario em formato.c. */
int formato_linha_alarme(char *saida, size_t max, const char *hash_anterior,
                         unsigned seq, const char *timestamp, const char *sensor_id,
                         const char *area_id, const char *tipo_medida,
                         const char *tipo_evento, const char *tipo_violacao,
                         double valor, int tem_min, double limite_min,
                         int tem_max, double limite_max, char novo_hash[65]);

/* Monta o rodape selado (total, hash_final, assinatura). `campo_total` e
 * "total_linhas" ou "total_eventos", conforme o tipo de arquivo. Devolve -1
 * se `saida` for curto demais. */
int formato_rodape(char *saida, size_t max, unsigned total, const char *hash_final,
                   const char *assinatura_b64, const char *campo_total);

#endif
