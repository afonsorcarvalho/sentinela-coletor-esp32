#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "esp_log.h"
#include "screen_dump.h"
#include "ui/ui.h"

static const char *TAG = "coletor";

void app_main(void) {
    ui_iniciar();
    ui_mock_iniciar();

    screen_dump_cfg_t sd = {
        .painel = ui_painel(),
        .largura = 800,
        .altura = 480,
        .travar = ui_travar_para_captura,
        .destravar = ui_destravar_para_captura,
    };
    ESP_ERROR_CHECK(screen_dump_iniciar(&sd));
    screen_dump_servir();

    while (1) {
        /* ESP_LOGI e nao printf: o screen_dump cala os logs durante a
         * transmissao pelo filtro global de esp_log_set_vprintf, e um printf
         * directo passa-lhe ao lado — cairia no meio dos 768 000 bytes
         * binarios e deslocava a imagem toda. */
        ESP_LOGI(TAG, "vivo");
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
