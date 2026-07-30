/* Base64 (alfabeto padrao RFC 4648, com padding '='). Escrito a mao para nao
 * trazer dependencia que nao existe no env:native. `base64_encode` e o que o
 * assinador (crypto/assinador.c) usa para as assinaturas ECDSA;
 * `base64_decode` nao tem chamador no firmware (o reparo de cauda da Task 8 le
 * hex de volta, nao base64) — quem o usa sao os testes, e em particular o
 * test_target_cripto, que descodifica a assinatura para conferir o DER. */
#ifndef CRYPTO_BASE64_H
#define CRYPTO_BASE64_H

#include <stddef.h>
#include <stdint.h>

/* Codifica `n` bytes de `dado` em base64, escrevendo em `saida` (ate
 * `saida_max` bytes, incluindo o terminador nulo). Devolve o numero de
 * caracteres escritos (sem contar o nulo), ou 0 se nao couber. */
size_t base64_encode(const uint8_t *dado, size_t n, char *saida, size_t saida_max);

/* Descodifica `texto` (terminado em nulo) para `saida` (ate `saida_max`
 * bytes). Devolve o numero de bytes decodificados, ou 0 em entrada invalida
 * (tamanho errado, caractere fora do alfabeto, ou saida sem espaco). */
size_t base64_decode(const char *texto, uint8_t *saida, size_t saida_max);

#endif /* CRYPTO_BASE64_H */
