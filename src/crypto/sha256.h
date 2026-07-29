/* SHA-256 vendorizado de B-Con/crypto-algorithms (dominio publico,
 * https://github.com/B-Con/crypto-algorithms). C puro, sem dependencias — usa-se
 * tal e qual no host (env:native) e no ESP32.
 *
 * sha256_hex() e o unico ponto de entrada que o resto do firmware deve usar. */
#ifndef CRYPTO_SHA256_H
#define CRYPTO_SHA256_H

#include <stddef.h>

#define SHA256_BLOCK_SIZE 32 /* SHA-256 produz um digest de 32 bytes */

typedef unsigned char sha256_byte_t;
typedef unsigned int sha256_word_t;

typedef struct {
    sha256_byte_t data[64];
    sha256_word_t datalen;
    unsigned long long bitlen;
    sha256_word_t state[8];
} sha256_ctx_t;

void sha256_init(sha256_ctx_t *ctx);
void sha256_update(sha256_ctx_t *ctx, const sha256_byte_t data[], size_t len);
void sha256_final(sha256_ctx_t *ctx, sha256_byte_t hash[SHA256_BLOCK_SIZE]);

/* Calcula o SHA-256 de `dado` (n bytes) e escreve o resultado em hex minusculo,
 * 64 caracteres + terminador nulo, em `saida`. */
void sha256_hex(const char *dado, size_t n, char saida[65]);

#endif /* CRYPTO_SHA256_H */
