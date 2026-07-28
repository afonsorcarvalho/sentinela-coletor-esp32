#ifndef ARMAZENAMENTO_SD_H
#define ARMAZENAMENTO_SD_H

/*
 * Cartao SD por SPI, montado em /sdcard.
 *
 * O SD e arquivo permanente, nao buffer (design §"SD e arquivo permanente"):
 * o Pi puxa os ficheiros, e a rotacao so acontece acima dos ~90%. Por isso
 * NUNCA se formata em falha de montagem — um cartao que nao monta pode ser um
 * cartao com prova la dentro.
 */

#define SD_PONTO_MONTAGEM "/sdcard"

/* 0 em sucesso. Nao formata nada em caso de falha. Tem de ser chamado DEPOIS de
 * ui_iniciar(), que e quem cria o barramento I2C e o expansor do CS. */
int armazenamento_montar_sd(void);

int armazenamento_montado(void);

/* Espaco do volume. Devolve 0 em sucesso; nao mexe nas saidas em erro. */
int armazenamento_espaco_kb(unsigned long *livre_kb, unsigned long *total_kb);

/*
 * Acrescenta uma linha (o '\n' e posto aqui) e forca a ida ao cartao antes de
 * devolver. O contrato manda flush por linha: uma leitura que ficou em cache e
 * uma leitura que nao existe se a energia falhar, e a cadeia de hash do dia
 * seguinte nao a poderia reconstruir.
 */
int armazenamento_anexar_linha(const char *caminho, const char *linha);

#endif
