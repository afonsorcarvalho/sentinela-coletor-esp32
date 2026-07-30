/* Assinador ECDSA P-256 do coletor. A chave privada nasce no primeiro boot,
 * vive no NVS ("coletor"/"ec_priv") e NAO SE RECUPERA: perde-la significa
 * re-enrolar o aparelho no Odoo e deixar sem prova todos os arquivos que ele
 * ja assinou.
 *
 * So corre no alvo — depende de mbedTLS e do NVS, portanto nao entra no
 * build_src_filter do env:native. Os testes vivem em test/test_target_cripto.
 *
 * O QUE SE ASSINA: os 64 CARACTERES ASCII do hash em hex, nao os 32 bytes que
 * eles representam. E o que o servidor faz (contrato/identidade.py chama
 * `assinar(chave, hash_hex.encode())`), e assinar os bytes crus produz uma
 * assinatura perfeitamente bem formada que nao verifica contra nada — todos os
 * arquivos seriam recusados sem nenhum erro deste lado.
 *
 * QUEM CHAMA E QUANDO: `assinador_iniciar()` tem de correr UMA VEZ no arranque,
 * antes de qualquer tarefa que assine ou leia a chave publica (hoje seriam a
 * tarefa de coleta e a tela de configuracao — nenhuma o faz ainda). E ela que
 * cria a trava que protege as outras tres; sem ela, elas devolvem erro em vez
 * de tocarem na chave. Depois disso as quatro sao seguras entre tarefas.
 *
 * CONVENCAO DE RETORNO: 0 em sucesso, negativo em erro. Nenhuma destas funcoes
 * TRUNCA: se a saida nao couber devolvem erro e deixam o buffer vazio (string
 * de comprimento zero) ou intocado — nunca meia assinatura, que do outro lado
 * seria indistinguivel de uma assinatura errada.
 */
#ifndef CRYPTO_ASSINADOR_H
#define CRYPTO_ASSINADOR_H

#include <stddef.h>

/* Nao ha chave utilizavel no NVS e gerar uma seria destrutivo — ou porque o
 * marcador diz que ja existiu (o blob esta corrompido, nao ausente), ou porque
 * nem sequer se conseguiu LER o NVS. O modulo recusa-se: sobrescrever apagaria
 * o ultimo vestigio fisico da identidade antiga.
 *
 * O que fica em RAM depende de quem chama: no arranque nao ha chave nenhuma e
 * as outras tres funcoes devolvem -1; numa RE-inicializacao a chave que ja
 * estava a funcionar CONTINUA viva e a assinar, e so o valor devolvido avisa.
 * Em qualquer dos casos o painel tem de o dizer, em vez de deixar o aparelho
 * re-identificar-se em silencio. */
#define ASSINADOR_ERRO_IDENTIDADE_PERDIDA (-2)

/* Assinatura DER de P-256: no maximo 72 bytes -> 96 caracteres de base64. */
#define ASSINADOR_SIG_B64_MAX 100
/* PEM de uma publica P-256: 179 caracteres. */
#define ASSINADOR_PEM_MAX 200
/* 32 octetos em hex + 31 ':' = 95 caracteres. */
#define ASSINADOR_FP_MAX 100

/*
 * Devolve 1 se e seguro GERAR uma chave nova, 0 se gerar apagaria uma
 * identidade que pode existir. Pura de proposito (nada de NVS, nada de
 * mbedTLS): e a unica parte desta decisao que se consegue testar sem por uma
 * placa real num estado que so se produz destruindo a chave dela.
 *
 *   abriu_ns  1 = o namespace foi lido, ou nao existe de todo (placa virgem).
 *             0 = NAO SE CONSEGUIU LER (sem memoria, por ex.). Nao saber nao e
 *             o mesmo que nao haver — nesse caso nunca se gera.
 *   tem_chave 1 = o blob "ec_priv" existe (mesmo que nao faca parse: ai esta
 *             corrompido, e por cima de corrompido nao se escreve).
 *   tem_marca 1 = o marcador "ec_gen" diz que ja existiu uma chave.
 *   pronto    1 = ja ha uma chave a funcionar em RAM.
 */
int assinador_deve_gerar(int abriu_ns, int tem_chave, int tem_marca, int pronto);

/* Carrega a chave do NVS; se nao existir NENHUMA (nem chave nem marcador),
 * gera uma P-256 e persiste-a. Pode ser chamada outra vez para recarregar: a
 * chave que estiver a funcionar so e substituida se a nova carregar bem. */
int assinador_iniciar(void);

/* Assina `hash_hex` (exactamente 64 caracteres hex) e escreve a assinatura DER
 * em base64 em `sig_b64`. `max` >= ASSINADOR_SIG_B64_MAX. */
int assinador_assinar_hash(const char *hash_hex, char *sig_b64, size_t max);

/* Chave publica em PEM (SubjectPublicKeyInfo), terminada em nulo.
 * `max` >= ASSINADOR_PEM_MAX. Aloca no heap por dentro (o
 * mbedtls_pk_write_pubkey_pem pede ~550 B, e nao os 91 de que uma EC precisa),
 * portanto sob pressao de memoria devolve erro. */
int assinador_pubkey_pem(char *saida, size_t max);

/* SHA-256 do DER SubjectPublicKeyInfo, em hex MAIUSCULO com ':' entre octetos —
 * o mesmo formato de fingerprint_publica() do servidor. */
int assinador_fingerprint(char saida[ASSINADOR_FP_MAX]);

#endif /* CRYPTO_ASSINADOR_H */
