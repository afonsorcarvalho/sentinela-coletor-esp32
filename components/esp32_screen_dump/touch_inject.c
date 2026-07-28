#include "touch_inject.h"

#include <stdio.h>
#include <string.h>

/* FreeRTOS.h primeiro: queue.h e task.h recusam-se a compilar sem ele. */
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#include "lvgl.h"

/* O timer de leitura do indev nasce com LV_DEF_REFR_PERIOD, hardcoded em
 * lv_indev_create(). Sao 33 ms, nao os 5 ms da tarefa que corre o
 * lv_timer_handler — expandir os comandos a 5 ms daria 6x as amostras
 * necessarias e o gesto duraria 6x mais. */
#define PERIODO_MS 33

#define AMOSTRAS_TAP 2
#define AMOSTRAS_LONGO 20 /* 660 ms > long_press_time (400 ms) */
#define AMOSTRAS_PARADO 6 /* 200 ms; ver comentario no DRAG */
#define AMOSTRAS_SOLTO 2
#define DRAG_MS_OMISSAO 500

typedef struct {
    int16_t x, y;
    bool pressionado;
} amostra_t;

static touch_inject_cfg_t cfg;
static QueueHandle_t fila;
static lv_indev_t *indev;

/* Estado retido. Com a fila vazia o LVGL continua a ler de 33 em 33 ms e tem
 * de ver o mesmo que na ultima amostra — devolver RELEASED por omissao
 * cortava qualquer arrasto ao primeiro atraso. */
static amostra_t ultima;

static void ler_sintetico(lv_indev_t *dev, lv_indev_data_t *dados) {
    (void)dev;
    amostra_t a;
    /* UMA amostra por chamada. `vect` e o delta entre leituras consecutivas e
     * `last_point` so avanca no fim de cada indev_pointer_proc: drenar a fila
     * de uma vez faz o LVGL ver um salto, nao um arrasto. E nada de
     * continue_reading — dava a todas as amostras o mesmo lv_tick_get() e
     * inflava a inercia. */
    if (xQueueReceive(fila, &a, 0) == pdTRUE) ultima = a;

    dados->point.x = ultima.x;
    dados->point.y = ultima.y;
    dados->state = ultima.pressionado ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;

    if (ultima.pressionado && cfg.ao_tocar) cfg.ao_tocar();
}

/* Enfileira n amostras iguais. Envio bloqueante: a fila drena a uma amostra
 * por 33 ms, portanto um arrasto longo apenas faz esperar quem chama. */
static void por(int x, int y, bool pressionado, int n) {
    /* Recortar ao ecra e obrigatorio. Fora dos limites o LVGL avisa por
     * printf directo (LV_LOG_PRINTF), que o filtro de logs do screen_dump nao
     * intercepta: o aviso cairia no meio dos 768 000 bytes da imagem
     * seguinte e corrompia-a. */
    if (x < 0) x = 0; else if (x >= cfg.largura) x = cfg.largura - 1;
    if (y < 0) y = 0; else if (y >= cfg.altura) y = cfg.altura - 1;

    amostra_t a = {(int16_t)x, (int16_t)y, pressionado};
    while (n-- > 0) xQueueSend(fila, &a, portMAX_DELAY);
}

static void esperar_fim(void) {
    while (uxQueueMessagesWaiting(fila) > 0) vTaskDelay(pdMS_TO_TICKS(PERIODO_MS));
    /* Margem para o LVGL processar o ultimo RELEASED e para a animacao de
     * encaixe do tileview acabar. Sem isto o "OK" chega antes do efeito e a
     * captura seguinte apanha a pagina a meio da transicao. */
    vTaskDelay(pdMS_TO_TICKS(400));
}

esp_err_t touch_inject_iniciar(const touch_inject_cfg_t *c) {
    if (!c || !c->largura || !c->altura || !c->travar || !c->destravar) {
        return ESP_ERR_INVALID_ARG;
    }
    cfg = *c;

    fila = xQueueCreate(32, sizeof(amostra_t));
    if (!fila) return ESP_ERR_NO_MEM;

    cfg.travar(cfg.ctx);
    indev = lv_indev_create();
    if (indev) {
        lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
        lv_indev_set_read_cb(indev, ler_sintetico);
    }
    cfg.destravar(cfg.ctx);

    return indev ? ESP_OK : ESP_ERR_NO_MEM;
}

bool touch_inject_comando(const char *linha) {
    if (!indev) return false;

    int x0, y0, x1, y1, ms, campos;

    if (sscanf(linha, "TAP %d %d", &x0, &y0) == 2) {
        por(x0, y0, true, AMOSTRAS_TAP);
        por(x0, y0, false, AMOSTRAS_SOLTO);

    } else if (sscanf(linha, "LONG %d %d", &x0, &y0) == 2) {
        por(x0, y0, true, AMOSTRAS_LONGO);
        por(x0, y0, false, AMOSTRAS_SOLTO);

    } else if ((campos = sscanf(linha, "DRAG %d %d %d %d %d",
                                &x0, &y0, &x1, &y1, &ms)) >= 4) {
        if (campos < 5 || ms < 2 * PERIODO_MS) ms = DRAG_MS_OMISSAO;
        int passos = ms / PERIODO_MS;

        por(x0, y0, true, 1);
        for (int i = 1; i <= passos; i++) {
            por(x0 + (x1 - x0) * i / passos, y0 + (y1 - y0) * i / passos, true, 1);
        }
        /* Parar 200 ms no destino antes de largar. E isto que torna o
         * resultado determinístico: o decaimento do historico de velocidade e
         * total para t >= 99 ms, portanto ao fim de 6 amostras paradas a
         * inercia (scroll_throw, 10%) e zero e o encaixe do tileview fica
         * puramente posicional — a pagina mais proxima de onde se parou. Sem
         * isto o resultado depende da velocidade e da falsos negativos. */
        por(x1, y1, true, AMOSTRAS_PARADO);
        por(x1, y1, false, AMOSTRAS_SOLTO);

    } else if (strcmp(linha, "RESET") == 0) {
        xQueueReset(fila);
        cfg.travar(cfg.ctx);
        ultima = (amostra_t){0, 0, false};
        lv_indev_reset(indev, NULL);
        cfg.destravar(cfg.ctx);

    } else {
        return false;
    }

    esperar_fim();
    printf("\nOK\n");
    fflush(stdout);
    return true;
}
