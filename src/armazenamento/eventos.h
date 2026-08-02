#ifndef ARMAZENAMENTO_EVENTOS_H
#define ARMAZENAMENTO_EVENTOS_H

#include "armazenamento/sd.h"

/*
 * Log tecnico do coletor. NAO E PROVA: nao e assinado, nao encadeia, e pode
 * ser apagado sem que nada no dossie mude. Existe para responder "o que
 * aconteceu aqui" quando alguem olhar para um cartao dias depois — que foi
 * exatamente o que faltou no incidente de 2026-08-01, em que o unico sinal
 * de que a placa tinha parado de gravar era um ESP_LOGW no serial, uma vez.
 *
 * Quem precisa de deixar rastro AUDITAVEL escreve no cabecalho assinado da
 * parte (`origem`), nao aqui.
 */

#define EVENTOS_CAMINHO     SD_PONTO_MONTAGEM "/eventos.log"
#define EVENTOS_TECTO_BYTES (256 * 1024)

/*
 * Uma linha, com a hora corrente a frente, ou o uptime enquanto nao houver
 * hora. Falha em silencio: um log que impede a coleta de correr seria pior
 * do que nao haver log. Sem cartao montado nao faz nada.
 */
/* Para anomalias, nao para o ritmo da coleta: sao dois fopen por evento num
 * cartao cujo CS mora atras do expansor I2C. Nao chamar por leitura. */
void eventos_registrar(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

#endif
