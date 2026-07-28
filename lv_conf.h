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

/* 96 KB: cinco telas vivas ao mesmo tempo (o tileview não destrói as que saem
 * de vista) mais o lv_chart do detalhe. Com 64 KB o chart falhava a alocar.
 * Sai de SRAM interna — se a T10 apertar por causa do mbedtls, o caminho é
 * LV_STDLIB_CLIB e mandar o pool para a PSRAM, não cortar telas. */
#define LV_MEM_SIZE (96 * 1024)

/* Escada de tamanhos. O valor do sensor é para ser lido de passagem, a metros
 * de distância; o resto é para quem parou à frente do painel. */
#define LV_FONT_MONTSERRAT_16 1
#define LV_FONT_MONTSERRAT_20 1
#define LV_FONT_MONTSERRAT_28 1
#define LV_FONT_MONTSERRAT_40 1 /* valor do sensor na densidade 6 */
#define LV_FONT_MONTSERRAT_48 1

/* QR do PEM da chave pública, na tela de provisionamento (T14 step 4).
 * É o único widget que o LVGL 9 não liga por default e de que precisamos. */
#define LV_USE_QRCODE 1

#define LV_USE_LOG 1
#define LV_LOG_PRINTF 1

#endif /* LV_CONF_H */
