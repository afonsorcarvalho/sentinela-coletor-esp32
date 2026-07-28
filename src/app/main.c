#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "ui/ui.h"

void app_main(void) {
    ui_iniciar();
    ui_mock_iniciar();
    while (1) {
        printf("[coletor] vivo\n");
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
