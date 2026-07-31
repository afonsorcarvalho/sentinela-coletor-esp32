#ifndef REDE_FTPD_PROTO_H
#define REDE_FTPD_PROTO_H

#include <stddef.h>

/*
 * Protocolo do servidor FTP read-only (D3): comandos e resolucao de caminho.
 *
 * Vive separado do ftpd.c porque e a FRONTEIRA DE CONFIANCA — uma linha de
 * texto que veio da rede vira um caminho no cartao — e essa e a parte que
 * precisa de testes. Aqui nao entra socket, nem FreeRTOS, nem lwip, nem
 * esp_*: e C puro, testado no host (test/test_ftpd_proto) em segundos.
 *
 * Tres invariantes vem do design e nao se negoceiam neste ficheiro:
 *
 *   - READ-ONLY sempre. STOR, DELE, RNFR, RNTO, MKD, RMD e APPE respondem
 *     `550 Permission denied` mesmo autenticado. E regulatorio: um Hub
 *     comprometido nao pode corromper prova ja assinada no cartao.
 *   - RAIZ TRAVADA. Nenhum argumento pode nomear nada fora da raiz.
 *   - PASSIVO apenas. PORT responde 502.
 */

/* Cabe o "/sdcard" + subdirectorio + o nome mais longo que o coletor gera
 * ("COL-XXXXXXXX_2026-07-31_leituras.parcial", 41 bytes). */
#define FTP_CAMINHO_MAX 128

typedef enum {
    FTP_ANON = 0,   /* sem USER aceite */
    FTP_USER_DADO,  /* USER bateu com o configurado, falta o PASS */
    FTP_AUTENTICADO
} ftp_estado_t;

/*
 * O que o chamador tem de fazer DEPOIS de responder. As accoes existem porque
 * as respostas destes comandos nao se sabem aqui: o 227 do PASV leva o IP e a
 * porta do socket, o 150/226 do RETR so depois de abrir o ficheiro, o 213 do
 * SIZE leva o tamanho. Nesses casos o ftp_processar devolve ZERO bytes e a
 * resposta e do ftpd.c; inventar meia resposta aqui era pior.
 */
typedef enum {
    FTP_NENHUMA = 0,
    FTP_LISTAR,   /* LIST / NLST — `pendente` e o directorio */
    FTP_ENVIAR,   /* RETR — `pendente` e o ficheiro */
    FTP_TAMANHO,  /* SIZE — `pendente` e o ficheiro */
    FTP_PASSIVO,  /* PASV — abrir o socket de dados e responder 227 */
    FTP_FECHAR    /* QUIT — a resposta ja esta escrita, fechar depois de a enviar */
} ftp_accao_t;

typedef struct {
    ftp_estado_t estado;
    /* VIRTUAL: relativo a raiz, comeca em "/". Nunca leva o prefixo do
     * cartao — o cliente nao tem gramatica nenhuma para nomear o que esta
     * fora, e e assim que a jaula se mantem fechada. */
    char cwd[FTP_CAMINHO_MAX];
    /* REAL: caminho no cartao, ja com a raiz, pronto para abrir. */
    char pendente[FTP_CAMINHO_MAX];
    ftp_accao_t accao;
} ftp_sessao_t;

/* Sessao nova: por autenticar, na raiz. */
void ftp_sessao_iniciar(ftp_sessao_t *s);

/*
 * Consome UMA linha de comando (o chamador ja tirou o CRLF) e produz a
 * resposta de controlo, ja com o CRLF.
 *
 * Devolve o numero de bytes escritos em `resposta` — que pode ser 0, e nesse
 * caso `s->accao` diz ao chamador o que responder — ou -1 se nao coube. No -1
 * a `resposta` fica VAZIA e o chamador fecha a ligacao: meia resposta e pior
 * do que nenhuma, porque o cliente fica a espera do resto ou casa o primeiro
 * digito com um erro que nao houve. Mesma regra do mqtt_payload.h.
 */
int ftp_processar(ftp_sessao_t *s, const char *linha, const char *raiz,
                  const char *utilizador, const char *senha,
                  char *resposta, size_t max);

/*
 * Resolve `arg` contra `cwd` e prende o resultado a `raiz`.
 *
 * 0 = caminho seguro, e `saida` fica com o caminho ABSOLUTO no cartao
 * (`raiz` + caminho virtual normalizado). -1 = fuga, argumento invalido ou
 * nao cabe, e quem chama responde 550.
 *
 * `raiz` vazia devolve o caminho VIRTUAL, que e a forma que o `cwd` guarda.
 */
int ftp_resolver(const char *raiz, const char *cwd, const char *arg,
                 char *saida, size_t max);

#endif
