#ifndef STUB_HOST_ESP_HEAP_CAPS_H
#define STUB_HOST_ESP_HEAP_CAPS_H

/*
 * Ver o cabecalho de freertos/FreeRTOS.h. No alvo, o batimento da coleta
 * imprime a heap interna e a capaz de DMA, que sao as duas grandezas que
 * quando acabam nao dao erro de logica nenhum — dao um cartao que nao le e um
 * Wi-Fi que cai (bancada 2026-07-31, ver TODO).
 *
 * No host nao ha heap com capacidades, e nao ha nada que valha a pena fingir:
 * devolver um numero grande e constante mantem a linha do batimento a compilar
 * e a passar nos testes sem inventar uma medicao que so o alvo pode fazer.
 */
#include <stddef.h>

#define MALLOC_CAP_INTERNAL 0x800
#define MALLOC_CAP_DMA      0x8

size_t heap_caps_get_free_size(unsigned caps);
size_t heap_caps_get_minimum_free_size(unsigned caps);

#endif
