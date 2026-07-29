#include <string.h>
#include "crypto/base64.h"

static const char ALFABETO[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

size_t base64_encode(const uint8_t *dado, size_t n, char *saida, size_t saida_max) {
    size_t necessario = ((n + 2) / 3) * 4;
    if (necessario + 1 > saida_max) {
        /* Sem isto, um chamador que confia no header (0 = invalido, mas ainda
         * le `saida`) apanha lixo da pilha em vez de string vazia. */
        if (saida_max) saida[0] = '\0';
        return 0;
    }

    size_t o = 0;
    size_t i = 0;
    for (; i + 3 <= n; i += 3) {
        uint32_t tripla = ((uint32_t)dado[i] << 16) | ((uint32_t)dado[i + 1] << 8) | dado[i + 2];
        saida[o++] = ALFABETO[(tripla >> 18) & 0x3f];
        saida[o++] = ALFABETO[(tripla >> 12) & 0x3f];
        saida[o++] = ALFABETO[(tripla >> 6) & 0x3f];
        saida[o++] = ALFABETO[tripla & 0x3f];
    }
    size_t resto = n - i;
    if (resto == 1) {
        uint32_t tripla = (uint32_t)dado[i] << 16;
        saida[o++] = ALFABETO[(tripla >> 18) & 0x3f];
        saida[o++] = ALFABETO[(tripla >> 12) & 0x3f];
        saida[o++] = '=';
        saida[o++] = '=';
    } else if (resto == 2) {
        uint32_t tripla = ((uint32_t)dado[i] << 16) | ((uint32_t)dado[i + 1] << 8);
        saida[o++] = ALFABETO[(tripla >> 18) & 0x3f];
        saida[o++] = ALFABETO[(tripla >> 12) & 0x3f];
        saida[o++] = ALFABETO[(tripla >> 6) & 0x3f];
        saida[o++] = '=';
    }
    saida[o] = '\0';
    return o;
}

/* -1 marca caractere fora do alfabeto; 64 e o valor do '='. */
static int valor_de(char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    if (c == '=') return 64;
    return -1;
}

size_t base64_decode(const char *texto, uint8_t *saida, size_t saida_max) {
    size_t len = strlen(texto);
    if (len == 0 || len % 4 != 0) return 0;

    size_t bytes_esperados = (len / 4) * 3;
    if (texto[len - 1] == '=') bytes_esperados--;
    if (texto[len - 2] == '=') bytes_esperados--;
    if (bytes_esperados > saida_max) return 0;

    size_t o = 0;
    for (size_t i = 0; i < len; i += 4) {
        int v0 = valor_de(texto[i]);
        int v1 = valor_de(texto[i + 1]);
        int v2 = valor_de(texto[i + 2]);
        int v3 = valor_de(texto[i + 3]);
        /* So o ultimo grupo pode ter '=', e so nas duas ultimas posicoes. */
        if (v0 < 0 || v0 == 64 || v1 < 0 || v1 == 64 || v2 < 0 || v3 < 0) return 0;
        if (v2 == 64 && v3 != 64) return 0;
        int ultimo = (i + 4 == len);
        if (!ultimo && (v2 == 64 || v3 == 64)) return 0;

        uint32_t tripla = ((uint32_t)v0 << 18) | ((uint32_t)v1 << 12) |
                          ((uint32_t)(v2 == 64 ? 0 : v2) << 6) | (uint32_t)(v3 == 64 ? 0 : v3);
        saida[o++] = (tripla >> 16) & 0xff;
        if (v2 != 64) saida[o++] = (tripla >> 8) & 0xff;
        if (v3 != 64) saida[o++] = tripla & 0xff;
    }
    return o;
}
