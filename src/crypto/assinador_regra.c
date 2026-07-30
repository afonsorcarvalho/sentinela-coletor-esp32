/* A decisao "posso gerar uma chave nova?" isolada do mbedTLS e do NVS, para
 * poder ser testada no host (env:native) em vez de exigir uma placa com o NVS
 * num estado que so se produz destruindo a identidade dela.
 *
 * Vive num ficheiro proprio por causa disso: o assinador.c inteiro nao compila
 * no host. Ver test/test_regra_assinador. */
#include "crypto/assinador.h"

int assinador_deve_gerar(int abriu_ns, int tem_chave, int tem_marca, int pronto) {
    /* Nao saber o que la esta nao autoriza escrever por cima. */
    if (!abriu_ns) return 0;
    /* O blob existe e nao carregou: esta corrompido, nao ausente. */
    if (tem_chave) return 0;
    /* Ja existiu uma identidade, mesmo que o blob tenha desaparecido. */
    if (tem_marca) return 0;
    /* Ha uma chave a funcionar em RAM; recarregar nao pode gerar outra. */
    if (pronto) return 0;
    return 1;
}
