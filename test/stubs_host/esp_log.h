#ifndef STUB_HOST_ESP_LOG_H
#define STUB_HOST_ESP_LOG_H

/*
 * Substituto do esp_log.h do IDF para o env:native.
 *
 * Existe para que `src/armazenamento/arquivo.c` — que e uma maquina de estados
 * de texto, nao codigo de hardware — possa ser compilado e testado no host. Os
 * tres defeitos criticos que a revisao da T8 encontrou eram todos reproduziveis
 * assim, em segundos, e nenhum precisava de placa.
 *
 * Escreve para stderr para nao se misturar com a saida do Unity.
 */
#include <stdio.h>

#define ESP_LOGE(tag, fmt, ...) fprintf(stderr, "[E %s] " fmt "\n", tag, ##__VA_ARGS__)
#define ESP_LOGW(tag, fmt, ...) fprintf(stderr, "[W %s] " fmt "\n", tag, ##__VA_ARGS__)
#define ESP_LOGI(tag, fmt, ...) fprintf(stderr, "[I %s] " fmt "\n", tag, ##__VA_ARGS__)
#define ESP_LOGD(tag, fmt, ...) ((void)0)

#endif
