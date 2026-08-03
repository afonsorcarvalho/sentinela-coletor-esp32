#ifndef STUB_HOST_ESP_TASK_WDT_H
#define STUB_HOST_ESP_TASK_WDT_H

/*
 * Ver o cabecalho de freertos/FreeRTOS.h. A tarefa de coleta inscreve-se no
 * Task Watchdog e alimenta-o uma vez por volta do laco (src/app/coleta.c), e o
 * test_coleta_arquivo compila esse .c inteiro no host.
 *
 * O QUE ESTE STUB NAO PODE PROVAR, e vale escrever para ninguem se enganar: no
 * host nao ha cao nenhum. Nem o timeout de 60 s, nem o panico, nem o reinicio
 * existem aqui — sao configuracao do IDF (CONFIG_ESP_TASK_WDT_*), e a unica
 * prova possivel deles e no artefato compilado, nao neste env. O que o teste
 * alcanca e so a FORMA: que a inscricao acontece uma vez, fora do laco, e que
 * o reset e chamado a cada volta.
 *
 * `esp_err_t` e um int no IDF e ESP_OK e zero; o coleta.c so precisa de os
 * comparar. Sem #ifndef porque nenhum outro stub do host os define — se um dia
 * um esp_err.h de mentira aparecer aqui, este bloco sai e passa a vir de la.
 */

#define ESP_OK 0

/* NULL = "a tarefa corrente", como no IDF. */
int esp_task_wdt_add(void *tarefa);
int esp_task_wdt_reset(void);

#endif
