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
 *
 * A jaula e ESTRUTURAL, e nao uma verificacao a posteriori: o caminho e
 * construido segmento a segmento a partir da raiz e um '..' a mais devolve
 * erro em vez de subir. Nao ha comparacao de prefixo em lado nenhum — nao ha
 * `strncmp(saida, raiz, n)` — e e por isso que o classico "/sdcardX" nao tem
 * por onde entrar: nunca se produz um caminho para depois se perguntar se ele
 * esta dentro. O que nao se consegue nomear nao precisa de ser recusado.
 */

/*
 * A MESMA conta do CAMINHO_MAX do armazenamento/arquivo.c:31, e tem de ficar a
 * mesma: e este modulo que serve os ficheiros que aquele escreve, portanto se
 * um mudar, o outro muda.
 *
 * Nome (arquivo.h:18): `<data>_<hub_id>-<coletor_id>_<tipo>[.pN].<ext>` — a
 * data PRIMEIRO, e os dois ids sao char[48] no config_agente.h. Logo:
 *   "/sdcard" (7) + '/' + data (10) + '_' + hub (47) + '-' + coletor (47)
 *   + '_' + "leituras" (8) + ".p99" (4, o maior sufixo de parte, ver
 *   ARQUIVO_PARTES_MAX) + ".parcial" (8) + NUL = 136.
 * E o `.corrompido` que o arquivo.c:350 poe de parte acrescenta 11 -> 147, que
 * e precisamente o ficheiro que mais se quer poder puxar daqui para perceber o
 * que se estragou. 160 cobre os dois com folga.
 */
#define FTP_CAMINHO_MAX 160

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
    /*
     * CWD — `pendente` e o directorio a confirmar. O chamador faz `stat` e
     * responde 250 ou 550; aqui so se sabe que o caminho e SINTACTICAMENTE
     * valido e que nao foge da raiz, nao que existe. Nao e cosmetico: um CWD
     * que mente leva a um LIST vazio, e um LIST vazio faz o Hub concluir que
     * nao ha prova para levar.
     *
     * O `cwd` ja foi escrito quando esta accao sai — optimisticamente, para
     * nao guardar aqui um estado "por confirmar" que so o chamador resolve.
     * QUEM CHAMA TEM DE guardar uma copia do `cwd` ANTES da chamada e repo-la
     * se o `stat` falhar. E um char[FTP_CAMINHO_MAX] na pilha dele e e a unica
     * coisa que este modulo lhe pede.
     */
    FTP_MUDAR_DIR,
    FTP_FECHAR    /* QUIT — a resposta ja esta escrita, fechar depois de a enviar */
} ftp_accao_t;

typedef struct {
    ftp_estado_t estado;
    /* VIRTUAL: relativo a raiz, comeca em "/". Nunca leva o prefixo do
     * cartao — o cliente nao tem gramatica nenhuma para nomear o que esta
     * fora, e e assim que a jaula se mantem fechada. */
    char cwd[FTP_CAMINHO_MAX];
    /* REAL: caminho no cartao, ja com a raiz, pronto para abrir. SO TEM
     * SIGNIFICADO quando `accao != FTP_NENHUMA` — ao contrario da `accao`, nao
     * e limpo a cada comando, portanto entre comandos fica la o do anterior. */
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
 *
 * A `resposta` fica sempre com uma string valida, INCLUINDO quando o retorno e
 * 0 ou -1: nesses dois casos fica vazia. Sem isso, um chamador que fizesse
 * `send(resposta, strlen(resposta))` em vez de usar o valor devolvido mandava
 * o lixo da pilha para a rede nos caminhos que nao escrevem nada (PASV, LIST,
 * NLST, RETR, SIZE, CWD). Usar o retorno continua a ser o certo; isto e para
 * que a alternativa errada tambem nao seja perigosa.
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
 * A `raiz` TEM DE ser nao-vazia e SEM barra final para uso real — e ela que
 * define a jaula, e passar "" ou "/sdcard/" e a unica forma de o chamador a
 * furar a partir de dentro. A raiz vazia nao e um descuido tolerado: e o modo
 * que devolve o caminho VIRTUAL, que e a forma que o `cwd` guarda, e so o
 * ftp_processar o usa.
 */
int ftp_resolver(const char *raiz, const char *cwd, const char *arg,
                 char *saida, size_t max);

#endif
