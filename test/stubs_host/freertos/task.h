#ifndef STUB_HOST_FREERTOS_TASK_H
#define STUB_HOST_FREERTOS_TASK_H

/* Ver o cabecalho de FreeRTOS.h. Nada disto corre nos testes — a tarefa de
 * coleta nao e criada — mas o compilador precisa das declaracoes. */
#include "freertos/FreeRTOS.h"

void vTaskDelay(TickType_t ticks);
void vTaskDelete(TaskHandle_t t);
int xTaskCreate(void (*fn)(void *), const char *nome, uint32_t pilha, void *arg,
                unsigned prio, TaskHandle_t *saida);
uint32_t uxTaskGetStackHighWaterMark(TaskHandle_t t);

#endif
