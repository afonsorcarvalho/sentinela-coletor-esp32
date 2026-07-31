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
 * de vista) mais o lv_chart do detalhe. Com 64 KB o chart falhava a alocar. */
#define LV_MEM_SIZE (96 * 1024)

/*
 * O pool vai para a PSRAM, e não para a SRAM interna. Este comentário já
 * previa o dia ("se a T10 apertar, o caminho é mandar o pool para a PSRAM, não
 * cortar telas"); o dia chegou com a T12.
 *
 * O QUE ESTAVA A ACONTECER, medido e não deduzido: sem estas duas linhas o
 * LVGL cai no array estático do `lv_mem_core_builtin.c` e os 96 KB aparecem
 * como `.bss.work_mem_int` no `firmware.map` — 98 304 bytes de DRAM interna
 * tomados antes de o firmware correr uma instrução. Na bancada de 2026-07-31
 * sobravam 4763 B de heap interna e 19 B de mínimo em memória capaz de DMA; o
 * driver do cartão deixava de alocar um buffer de sector, e o que se via era o
 * arquivo do dia a não abrir, o Wi-Fi a cair e o MQTT a dizer que o broker
 * estava inalcançável. Quatro sintomas, uma causa.
 *
 * O projecto irmão (esp32-Fitadigital, `src/lv_conf.h:48-58`) fez esta mesma
 * mudança nesta mesma placa, pela mesma razão, e escreveu-a: com o pool
 * interno sobravam-lhe ~25 KB e o `xSemaphoreCreateRecursiveMutex` chegava a
 * abortar.
 *
 * O que isto NÃO muda: o desenho. Em `LV_DISPLAY_RENDER_MODE_DIRECT` os
 * framebuffers já vivem na PSRAM, portanto o caminho quente é o mesmo. O que
 * passa a vir da PSRAM é o `lv_malloc` de criação e destruição de objectos,
 * que não corre por quadro.
 */
#define LV_MEM_POOL_INCLUDE "esp_heap_caps.h"
#define LV_MEM_POOL_ALLOC(size) heap_caps_malloc(size, MALLOC_CAP_SPIRAM)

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
