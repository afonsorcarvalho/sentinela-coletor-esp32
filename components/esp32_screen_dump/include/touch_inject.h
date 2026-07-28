/*
 * Injeccao de toque sintetico: TAP, LONG e DRAG pelo serial, para exercitar a
 * UI sem dedos. Companheiro do screen_dump — a captura da olhos, isto da maos.
 *
 * Um SEGUNDO lv_indev_t do tipo POINTER, com read_cb proprio, em vez de
 * encadear o read_cb do digitalizador: cada lv_indev_t tem a sua propria
 * maquina de estados (last_point, vect, scroll_obj, temporizador de long
 * press). Partilhando um indev, o toque real e o sintetico pisavam-se.
 *
 * ISTO NAO TESTA O DIGITALIZADOR. Nem o I2C, nem a calibracao, nem o vidro. Se
 * o touch estiver espelhado em X, a injeccao passa em todos os testes e o
 * painel continua avariado — isso so um dedo humano deteta, uma vez.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

typedef struct {
    uint16_t largura;
    uint16_t altura;
    /* Lock do LVGL. Obrigatorios, ao contrario dos do screen_dump:
     * lv_indev_create e lv_indev_reset mexem em estruturas vivas da tarefa
     * do LVGL. */
    void (*travar)(void *ctx);
    void (*destravar)(void *ctx);
    void *ctx;
    /* Chamado em cada amostra PRESSED. No coletor e o ui_marcar_toque(): sem
     * ele o carrossel nao congela e a pagina muda debaixo do arrasto — o teste
     * falharia por um motivo que nao e o testado. */
    void (*ao_tocar)(void);
} touch_inject_cfg_t;

esp_err_t touch_inject_iniciar(const touch_inject_cfg_t *cfg);

/*
 * Interpreta uma linha de comando:
 *
 *   TAP  <x> <y>                    2 PRESSED + 2 RELEASED
 *   LONG <x> <y>                    20 PRESSED + 2 RELEASED (>400 ms)
 *   DRAG <x0> <y0> <x1> <y1> [ms]   1 + N interpoladas + 6 paradas + 2 RELEASED
 *   RESET                           lv_indev_reset + esvazia a fila
 *
 * Devolve false se a linha nao for para aqui, para o dispatcher a poder passar
 * adiante. Bloqueia ate a fila esvaziar e so entao responde "OK", para a
 * captura seguinte ja apanhar o efeito.
 */
bool touch_inject_comando(const char *linha);
