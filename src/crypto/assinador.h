/* Assinador ECDSA P-256 do coletor. A chave privada nasce no primeiro boot,
 * vive no NVS ("coletor"/"ec_priv") e NAO SE RECUPERA: um nvs_flash_erase
 * apaga a identidade do aparelho e obriga a re-enrolar no Odoo.
 *
 * So corre no alvo — depende de mbedTLS e do NVS, portanto nao entra no
 * build_src_filter do env:native. Os testes vivem em test/test_target_cripto.
 *
 * O QUE SE ASSINA: os 64 CARACTERES ASCII do hash em hex, nao os 32 bytes que
 * eles representam. E o que o servidor faz (contrato/identidade.py chama
 * `assinar(chave, hash_hex.encode())`), e assinar os bytes crus produz uma
 * assinatura perfeitamente bem formada que nao verifica contra nada — todos os
 * arquivos seriam recusados sem nenhum erro deste lado. */
#ifndef CRYPTO_ASSINADOR_H
#define CRYPTO_ASSINADOR_H

#include <stddef.h>

/* Carrega a chave do NVS; se nao existir, gera uma P-256 e persiste-a.
 * Re-entrante: chamar outra vez recarrega do NVS. 0 em sucesso. */
int assinador_iniciar(void);

/* Assina `hash_hex` (exactamente 64 caracteres hex) e escreve a assinatura DER
 * em base64 em `sig_b64`. 0 em sucesso. */
int assinador_assinar_hash(const char *hash_hex, char *sig_b64, size_t max);

/* Chave publica em PEM (SubjectPublicKeyInfo), terminada em nulo. Precisa de
 * ~180 bytes. 0 em sucesso. */
int assinador_pubkey_pem(char *saida, size_t max);

/* SHA-256 do DER SubjectPublicKeyInfo, em hex MAIUSCULO com ':' entre octetos —
 * 95 caracteres + nulo, o mesmo formato de fingerprint_de_publica() do
 * servidor. 0 em sucesso. */
int assinador_fingerprint(char saida[100]);

#endif /* CRYPTO_ASSINADOR_H */
