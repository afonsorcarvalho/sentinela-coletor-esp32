/*
 * Config do LVGL 9. Tudo o que não estiver aqui cai no default de
 * lv_conf_internal.h — não copiar o template inteiro.
 *
 * O componente LVGL do ESP-IDF liga CONFIG_LV_CONF_SKIP por default, o que
 * ignoraria este ficheiro. Por isso o CMakeLists.txt da raiz define
 * LV_CONF_PATH, que tem prioridade sobre o SKIP.
 */
#ifndef LV_CONF_H
#define LV_CONF_H

/* Painel RGB565 — bate com bits_per_pixel = 16 do esp_lcd. */
#define LV_COLOR_DEPTH 16

#define LV_MEM_SIZE (64 * 1024)

/* Fonte grande: 800x480 a 1 m de distância. */
#define LV_FONT_MONTSERRAT_28 1

#define LV_USE_LOG 1
#define LV_LOG_PRINTF 1

#endif /* LV_CONF_H */
