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
 *
 * Convencao de retorno (formato_montar_cabecalho, formato_linha_leitura,
 * formato_linha_alarme, formato_rodape): devolvem o numero de bytes escritos
 * em `saida` (sem contar o NUL) em sucesso, ou -1 se os identificadores
 * validados forem invalidos OU se `saida` for curto demais para o conteudo —
 * ver o comentario de cada funcao em formato.c para saber que campos sao
 * validados. `formato_identificador_valido` foge a regra: devolve 1/0
 * (valido/invalido), nao um comprimento. `formato_hash_seed` nao devolve
 * nada — escreve sempre exatamente 64 hex + NUL.
 *
 * Os -1 de "saida curto demais" NAO tem o mesmo contrato de estado em todas:
 * formato_linha_leitura e formato_linha_alarme deixam `saida` E `novo_hash`
 * intocados (o comprimento final so se sabe depois de montar `sem_hash`, e o
 * guard corre antes de qualquer escrita); formato_montar_cabecalho e
 * formato_rodape usam um unico snprintf direto para `saida` e por isso podem
 * deixar `saida` com o conteudo TRUNCADO no -1 — ver a nota em cada
 * declaracao abaixo.
 */

#define COLUNAS_LEITURAS "seq|timestamp|sensor_id|area_id|tipo_medida|valor|unidade|" \
                         "protocolo_origem|status_leitura|cert_ver|cal_ganho|cal_offset|hash|sig"
#define COLUNAS_ALARMES  "seq|timestamp|sensor_id|area_id|tipo_medida|tipo_evento|" \
                         "tipo_violacao|valor|limite_min_vigente|limite_max_vigente|hash|sig"

int  formato_identificador_valido(const char *valor);

/* Monta o cabecalho canonico (schema_version, tipo_arquivo, ids, colunas...).
 * So coletor_id/hub_id/cliente_id/site_id sao validados — ver o comentario
 * em formato.c.
 * Se `saida` for curto demais, devolve -1 mas `saida` fica com o cabecalho
 * TRUNCADO (mesmo caminho de formato_rodape, nao o de intocado das duas
 * funcoes de linha) — quem alimentar formato_hash_seed com isto sem checar
 * o -1 semeia a cadeia com um cabecalho incompleto. */
int  formato_montar_cabecalho(char *saida, size_t max, const char *tipo_arquivo,
                              const char *coletor_id, const char *hub_id,
                              const char *fingerprint, const char *data_referencia,
                              const char *timezone_offset, const char *firmware_version,
                              const char *cliente_id, const char *site_id);

/* Semeia a cadeia de hash: SHA-256 do cabecalho canonico. Alimentar com o
 * cabecalho ANTES de acrescentar hdr_sig — o seed e sobre o cabecalho
 * canonico, nao sobre o ficheiro (Task 8 acrescenta uma linha
 * "# hdr_sig: ..." depois do cabecalho, e essa linha fica de fora deste
 * hash). */
void formato_hash_seed(const char *cabecalho_canonico, char saida[65]);

/* Monta a linha de leitura sem o campo `sig` (assinatura fica para outra
 * task) e encadeia o hash com o da linha anterior. So sensor_id/area_id sao
 * validados — ver o comentario em formato.c. */
int formato_linha_leitura(char *saida, size_t max, const char *hash_anterior,
                          unsigned seq, const char *timestamp, const char *sensor_id,
                          const char *area_id, const char *tipo_medida, double valor,
                          const char *unidade, const char *protocolo_origem,
                          const char *status_leitura, int cert_ver,
                          double cal_ganho, double cal_offset, char novo_hash[65]);

/* Monta a linha de alarme sem o campo `sig` e encadeia o hash com o da linha
 * anterior. `tem_min`/`tem_max` a zero escrevem o travessao "\xE2\x80\x94"
 * (U+2014) no lugar do limite, tal como o `None` do Python. So
 * sensor_id/area_id sao validados — ver o comentario em formato.c. */
int formato_linha_alarme(char *saida, size_t max, const char *hash_anterior,
                         unsigned seq, const char *timestamp, const char *sensor_id,
                         const char *area_id, const char *tipo_medida,
                         const char *tipo_evento, const char *tipo_violacao,
                         double valor, int tem_min, double limite_min,
                         int tem_max, double limite_max, char novo_hash[65]);

/* Monta o rodape selado (total, hash_final, assinatura). `campo_total` e
 * "total_linhas" ou "total_eventos", conforme o tipo de arquivo. Nenhum dos
 * tres e validado — ver o comentario em formato.c sobre porque isso e
 * seguro aqui e nao seria num campo vindo de fora.
 * Se `saida` for curto demais, devolve -1 mas `saida` fica com o rodape
 * TRUNCADO (nao com o buffer intocado como nas duas funcoes de linha) —
 * nao gravar `saida` nesse caminho. */
int formato_rodape(char *saida, size_t max, unsigned total, const char *hash_final,
                   const char *assinatura_b64, const char *campo_total);

#endif
