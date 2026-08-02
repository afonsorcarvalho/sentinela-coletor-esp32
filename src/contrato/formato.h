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

/*
 * Tamanhos de buffer para quem consome isto. Ficaram de fora ate existir o
 * primeiro chamador (a Task 8), e o proprio plano dela mostrou porque e que
 * faziam falta: mandava `char linha[512]`, que e curto.
 *
 * FORMATO_LINHA_MAX e o maximo que uma chamada BEM SUCEDIDA de
 * formato_linha_leitura/alarme pode produzir: o `sem_hash` interno tem 512
 * bytes (511 uteis) + '|' + 64 hex + NUL = 577. Um buffer menor nao trunca
 * nada — devolve -1 — mas devolve-o so em entrada longa e legal, ou seja
 * raramente e sem sintoma local.
 */
#define FORMATO_LINHA_MAX  577
#define FORMATO_RODAPE_MAX 256
#define FORMATO_HASH_HEX   65

#define COLUNAS_LEITURAS "seq|timestamp|sensor_id|area_id|tipo_medida|valor|unidade|" \
                         "protocolo_origem|status_leitura|cert_ver|cal_ganho|cal_offset|hash|sig"
#define COLUNAS_ALARMES  "seq|timestamp|sensor_id|area_id|tipo_medida|tipo_evento|" \
                         "tipo_violacao|valor|limite_min_vigente|limite_max_vigente|hash|sig"

int  formato_identificador_valido(const char *valor);

/* Origens validas para o cabecalho de uma parte. Conjunto FECHADO: um valor
 * fora desta lista e recusado com -1, porque `origem` entra dentro do
 * `hdr_sig` e o Hub decide auditoria a partir dele. Uma origem inventada
 * passaria a validacao de assinatura e nao teria significado do outro lado. */
#define FORMATO_ORIGEM_NORMAL      "normal"
#define FORMATO_ORIGEM_POS_SELAGEM "reabertura_pos_selagem"
#define FORMATO_ORIGEM_FALHA_GRAV  "falha_de_gravacao"
#define FORMATO_ORIGEM_REC_FILA    "recuperacao_fila"
#define FORMATO_ORIGEM_REC_SEM_ANC "recuperacao_sem_ancora"
/* Acrescentar aqui obriga a acrescentar tambem em origem_valida(), no
 * formato.c — esquecer produz uma origem que o firmware recusa em silencio. */

/* Monta o cabecalho canonico (schema_version, tipo_arquivo, ids, colunas...).
 * So coletor_id/hub_id/cliente_id/site_id sao validados — ver o comentario
 * em formato.c.
 *
 * PARTE E ORIGEM: `parte` 1 com `origem` "normal" emite o cabecalho de sempre,
 * em schema_version 3, byte a byte. Qualquer outra combinacao emite
 * schema_version 4 com `parte`, `seq_inicial`, `continua_de_hash` e `origem`
 * entre firmware_version e colunas. E deliberado que o dia comum nao mude: o
 * Hub so precisa aprender o formato novo para os arquivos que nasceram de uma
 * anomalia, e um coletor que nunca falhe nunca emite um v4.
 *
 * `continua_de_hash` a NULL escreve "N/A" — e o caso da primeira parte, que
 * nao continua de nada; qualquer `parte > 1` exige um `continua_de_hash` nao
 * nulo, e quando presente ele tem de ser 64 hex (mesmo formato de
 * sha256_hex) ou e recusado com -1. Sem essa checagem um `continua_de_hash`
 * vindo do hash_final lido do cartao — o unico campo aqui que NAO passa pela
 * limpeza do config_agente.c — poderia forjar um "# origem: normal" antes do
 * real e enganar um parser que pega a primeira ocorrencia. `parte` e
 * `seq_inicial` tambem sao recusados a zero.
 *
 * Se `saida` for curto demais, devolve -1 mas `saida` fica com o cabecalho
 * TRUNCADO (mesmo caminho de formato_rodape, nao o de intocado das duas
 * funcoes de linha) — quem alimentar formato_hash_seed com isto sem checar
 * o -1 semeia a cadeia com um cabecalho incompleto. */
int  formato_montar_cabecalho(char *saida, size_t max, const char *tipo_arquivo,
                              const char *coletor_id, const char *hub_id,
                              const char *fingerprint, const char *data_referencia,
                              const char *timezone_offset, const char *firmware_version,
                              const char *cliente_id, const char *site_id,
                              unsigned parte, unsigned seq_inicial,
                              const char *continua_de_hash, const char *origem);

/* Semeia a cadeia de hash: SHA-256 do cabecalho canonico. Alimentar com o
 * cabecalho ANTES de acrescentar hdr_sig — o seed e sobre o cabecalho
 * canonico, nao sobre o ficheiro (Task 8 acrescenta uma linha
 * "# hdr_sig: ..." depois do cabecalho, e essa linha fica de fora deste
 * hash). */
void formato_hash_seed(const char *cabecalho_canonico, char saida[65]);

/* Um elo da cadeia: SHA-256 de `hash_anterior` concatenado com a linha SEM os
 * campos hash e sig. E o mesmo que formato.hash_linha() do Python.
 *
 * Era `static` ate a Task 8 — a reparacao de cauda trabalha sobre uma linha de
 * TEXTO lida do cartao, nao sobre campos tipados, portanto nao pode passar por
 * formato_linha_leitura/alarme para recalcular o elo. Exportar nao muda um byte
 * do que se emite: as duas funcoes de linha continuam a chamar exactamente
 * isto. */
void formato_encadear(const char *hash_anterior, const char *linha_sem_hash,
                      char saida[65]);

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

/* Le `total` e `hash_final` de um rodape ja selado. `texto` e a CAUDA do
 * arquivo, nao o arquivo inteiro -- quem chama le os ultimos bytes, TERMINA O
 * BUFFER EM '\0' e passa-o aqui, porque um dia com 30000 linhas nao cabe na
 * RAM desta placa. Sem o terminador isto le para alem do buffer.
 *
 * Aceita "total_linhas" (leituras) e "total_eventos" (alarmes). Devolve 0 em
 * sucesso, -1 se nao ha rodape reconhecivel ou se o hash nao tem os 64 hex
 * exatos -- um hash curto semeava a cadeia da parte seguinte com lixo, e o dia
 * inteiro deixava de encadear sem que nada gritasse. */
int formato_parse_rodape(const char *texto, unsigned *total,
                         char hash_final[FORMATO_HASH_HEX]);

/* Le `seq_inicial` e `continua_de_hash` do bloco de parte de um cabecalho
 * canonico. `cabecalho` e o cabecalho canonico INTEIRO e terminado em '\0' --
 * o mesmo texto que formato_hash_seed recebe, sem o `# hdr_sig:`.
 *
 * Devolve 0 so quando os DOIS campos estao la e sao validos; -1 caso
 * contrario, que e tanto o schema_version 3 (parte 1 comum, sem bloco nenhum)
 * como o "N/A" da parte 1 com origem anomala. Os dois juntos ou nenhum: semear
 * a cadeia no hash da parte anterior e ao mesmo tempo recomecar o `seq` em 1
 * daria um arquivo com numeros repetidos e cadeia intacta -- um erro que passa
 * pelo validador.
 *
 * Existe para a reparacao de cauda. Da parte 2 em diante a cadeia NAO semeia no
 * hash do proprio cabecalho, e quem relesse o arquivo sem estes dois campos
 * recalcularia tudo a partir da semente errada, nao bateria na primeira linha e
 * truncaria a parte inteira. */
int formato_parse_cabecalho_parte(const char *cabecalho, unsigned *seq_inicial,
                                  char continua_de_hash[FORMATO_HASH_HEX]);

#endif
