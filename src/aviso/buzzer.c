#include "aviso/buzzer.h"

#include "aviso/padrao.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "ui/ui.h"

#define BUZZER_DO 0
#define PASSO_MS 50
/* Acima da tarefa do LVGL, que corre a 4 (ui.c): o buzzer tem de tocar com a UI
 * encravada, e e nessa altura que mais importa. A 4 ficaria a repartir fatias
 * com ela em vez de a interromper — o padrao chegaria ao DO0 tarde e torto. */
#define PRIORIDADE 5
/* 3072 e o menor stack que este projecto da a uma tarefa (metricas, em ui.c);
 * coleta e mock levam 4096 e o LVGL 8192. A conta pura do padrao.c cabia em
 * muito menos, mas o i2c_master_transmit traz driver atras e um overflow aqui
 * paga-se num boot-loop dificil de ler. O KB de folga sai barato. */
#define STACK 3072

/*
 * Tarefa propria e nao um temporizador do LVGL, pela mesma razao da prioridade.
 *
 * Unica chamadora do aviso_buzzer_ligado, como o padrao.h exige: aquilo avanca
 * estado, e uma segunda chamada no mesmo tick re-ancorava o padrao.
 *
 * 50 ms e a resolucao que o trio de 100 ms exige — com 100 ms de passo o
 * primeiro bipe podia cair inteiro entre duas amostras.
 */
static void tarefa_buzzer(void *arg) {
    (void)arg;
    int anterior = -1;
    while (1) {
        uint32_t agora = (uint32_t)(esp_timer_get_time() / 1000);
        int ligado = aviso_buzzer_ligado(agora);
        /* So escrever na transicao: cada escrita e uma transaccao I2C a competir
         * com o touch e com o CS do cartao. A 50 ms seriam 20 por segundo sem
         * necessidade nenhuma. */
        if (ligado != anterior) {
            ui_saida_isolada(BUZZER_DO, ligado);
            anterior = ligado;
        }
        vTaskDelay(pdMS_TO_TICKS(PASSO_MS));
    }
}

void buzzer_iniciar(void) {
    /* Garantir silencio no arranque: um aparelho que apita durante o boot ensina
     * o instalador a ignorar o buzzer no primeiro minuto de vida. */
    ui_saida_isolada(BUZZER_DO, 0);
    xTaskCreate(tarefa_buzzer, "buzzer", STACK, NULL, PRIORIDADE, NULL);
}
