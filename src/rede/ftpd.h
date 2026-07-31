#ifndef REDE_FTPD_H
#define REDE_FTPD_H

#include <stdint.h>

/*
 * Servidor FTP passivo e SOMENTE LEITURA sobre o cartao SD (design D2/D3): o
 * Hub PUXA os ficheiros, o coletor nunca empurra e nunca aceita escrita, para
 * que um Hub comprometido nao consiga corromper prova ja assinada.
 *
 * A gramatica de comandos e a resolucao de caminhos vivem no ftpd_proto.h, que
 * e C puro e testado no host. Aqui so ha sockets, tarefa e cartao.
 *
 * Uma sessao de cada vez: uma segunda ligacao leva 421 e e fechada na hora, em
 * vez de ficar em fila atras de um cliente que possa ter morrido.
 */

/*
 * Arranca a tarefa do servidor. Chamar DEPOIS do WiFi (precisa da pilha IP) e
 * depois do armazenamento_montar_sd().
 *
 * As credenciais sao copiadas; o chamador nao precisa de as manter vivas.
 *
 * Devolve 0 so quando o servidor esta MESMO de pe — socket a escutar na porta e
 * tarefa criada. -1 se as credenciais nao servem (senha vazia NAO arranca nada:
 * um FTP sem senha por cima do cartao da prova e pior do que nao haver FTP), -2
 * se nao subiu (sem mutex, porta ocupada, ou sem memoria para a tarefa).
 *
 * O socket abre-se AQUI e nao dentro da tarefa, precisamente para que a porta
 * ocupada chegue a quem chamou em vez de virar um log num contexto que ja
 * ninguem observa.
 */
int ftpd_iniciar(uint16_t porta, const char *usuario, const char *senha);

#endif
