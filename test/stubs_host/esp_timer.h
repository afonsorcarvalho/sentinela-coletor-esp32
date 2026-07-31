#ifndef STUB_HOST_ESP_TIMER_H
#define STUB_HOST_ESP_TIMER_H

/* Ver o cabecalho de freertos/FreeRTOS.h. O relogio monotono e o que os prazos
 * do laco usam (sonda do cartao, batimento, intervalo de leitura); nos testes
 * quem o controla e o proprio teste. */
#include <stdint.h>

int64_t esp_timer_get_time(void);

#endif
