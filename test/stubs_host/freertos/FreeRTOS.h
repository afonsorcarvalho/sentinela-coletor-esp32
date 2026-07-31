#ifndef STUB_HOST_FREERTOS_H
#define STUB_HOST_FREERTOS_H

/*
 * O minimo do FreeRTOS para o `src/app/coleta.c` compilar no host.
 *
 * A maquina de estados do arquivo diario (`manter_arquivo`) e uma funcao pura de
 * cinco entradas — data, ha hora, ha cartao, ha identidade, versao da config — e
 * dois dos defeitos mais caros da revisao viviam la dentro. Nenhum precisava de
 * placa; precisavam so de que o ficheiro compilasse fora dela.
 *
 * O laco (`tarefa_coleta`) e compilado mas NUNCA corre nos testes: tem um
 * while(1). O que se exercita e o que esta abaixo dele.
 */
#include <stdint.h>

typedef uint32_t TickType_t;
typedef void *TaskHandle_t;

#define portMAX_DELAY 0xFFFFFFFFu
#define pdMS_TO_TICKS(ms) ((TickType_t)(ms))

#endif
