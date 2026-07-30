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

/* O env:native redefine isto para um directorio local, porque o
 * armazenamento/arquivo.c monta caminhos a partir daqui e os seus testes de
 * host precisam de escrever algures que exista. No alvo nada muda. */
#ifndef SD_PONTO_MONTAGEM
#define SD_PONTO_MONTAGEM "/sdcard"
#endif

/* 0 em sucesso. Nao formata nada em caso de falha. Tem de ser chamado DEPOIS de
 * ui_iniciar(), que e quem cria o barramento I2C e o expansor do CS. */
int armazenamento_montar_sd(void);

int armazenamento_montado(void);

/*
 * Sonda o cartao e actualiza o estado. Chamar de 5 em 5 s, nao mais: o CS vive
 * atras do expansor I2C, portanto cada transaccao SPI carrega latencia de I2C.
 *
 * Devolve 1 se o estado MUDOU nesta chamada — quem chama so mexe na UI e no
 * buzzer na transicao, nao a cada sonda.
 *
 * BLOQUEIA o chamador. Com cartao presente e um CMD13, microssegundos. SEM
 * cartao percorre a escada de frequencias inteira da montagem, e cada degrau
 * paga um vTaskDelay(20 ms) entre os dois CMD0 que a entrada em modo SPI exige
 * — da ordem da centena de milissegundos por sonda. Nao chamar do contexto do
 * LVGL nem de qualquer callback com prazo; quer tarefa propria. E nao chamar em
 * paralelo com armazenamento_anexar_linha: partilham o mesmo SPI e o mesmo
 * expansor, e nada aqui serializa isso.
 */
int armazenamento_reavaliar(void);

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
