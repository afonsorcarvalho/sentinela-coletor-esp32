#include <stdio.h>
#include <string.h>
#include "contrato/formato.h"
#include "crypto/sha256.h"

int formato_identificador_valido(const char *valor) {
    for (const char *p = valor; *p; p++) {
        if (*p == '|' || *p == '\n' || *p == '\r') return 0;
    }
    return 1;
}

int formato_montar_cabecalho(char *saida, size_t max, const char *tipo_arquivo,
                             const char *coletor_id, const char *hub_id,
                             const char *fingerprint, const char *data_referencia,
                             const char *timezone_offset, const char *firmware_version,
                             const char *cliente_id, const char *site_id) {
    /* So estes 4 campos sao validados. `fingerprint`, `data_referencia`,
     * `timezone_offset`, `firmware_version` e `tipo_arquivo` entram sem
     * verificacao — um '\n' em qualquer um deles forja uma linha extra no
     * cabecalho (ex.: fingerprint = "9F\n# cliente_id: OUTRO" duplica o
     * cliente_id). E a mesma assimetria do contrato/formato.py de referencia;
     * nao alargar isto aqui sem alargar la, senao os dois lados divergem byte
     * a byte. */
    const char *ids[] = {coletor_id, hub_id, cliente_id, site_id};
    for (size_t i = 0; i < 4; i++) {
        if (!formato_identificador_valido(ids[i])) return -1;
    }
    int eh_leituras = strcmp(tipo_arquivo, "leituras") == 0;
    int n = snprintf(saida, max,
        "# schema_version: 3\n"
        "# tipo_arquivo: %s\n"
        "# cliente_id: %s\n"
        "# site_id: %s\n"
        "# coletor_id: %s\n"
        "# hub_id: %s\n"
        "# coletor_pubkey_fingerprint: %s\n"
        "# data_referencia: %s\n"
        "# timezone_offset: %s\n"
        "# firmware_version: %s\n"
        "# colunas: %s\n%s",
        tipo_arquivo, cliente_id, site_id, coletor_id, hub_id, fingerprint,
        data_referencia, timezone_offset, firmware_version,
        eh_leituras ? COLUNAS_LEITURAS : COLUNAS_ALARMES,
        eh_leituras ? "# dia_anterior_hash_final: N/A\n" : "");
    if (n < 0 || (size_t)n >= max) return -1;
    return n;
}

void formato_hash_seed(const char *cabecalho_canonico, char saida[65]) {
    sha256_hex(cabecalho_canonico, strlen(cabecalho_canonico), saida);
}
