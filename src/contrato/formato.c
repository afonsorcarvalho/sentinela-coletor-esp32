#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "contrato/formato.h"
#include "contrato/fmt_num.h"
#include "crypto/sha256.h"

int formato_identificador_valido(const char *valor) {
    for (const char *p = valor; *p; p++) {
        if (*p == '|' || *p == '\n' || *p == '\r') return 0;
    }
    return 1;
}

/* Repete a lista do formato.h porque um #define nao da para percorrer em
 * runtime; e por isso que acrescentar uma origem exige tocar nos dois
 * lugares (ver a nota junto as macros). */
static int origem_valida(const char *origem) {
    static const char *validas[] = {
        FORMATO_ORIGEM_NORMAL, FORMATO_ORIGEM_POS_SELAGEM,
        FORMATO_ORIGEM_FALHA_GRAV, FORMATO_ORIGEM_REC_FILA,
        FORMATO_ORIGEM_REC_SEM_ANC,
    };
    if (!origem) return 0;
    for (size_t i = 0; i < sizeof validas / sizeof validas[0]; i++) {
        if (strcmp(origem, validas[i]) == 0) return 1;
    }
    return 0;
}

static int eh_hex_min(char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
}

/* `continua_de_hash` e o unico campo desta funcao que NAO vem da config (que
 * o config_agente.c ja limpa) — vem do hash_final da parte anterior, lido do
 * cartao. Por isso e validado aqui e nao la: um '\n' nele emite um
 * "# origem: normal" ANTES do real, e o parser que pega a primeira ocorrencia
 * ve uma parte anomala como dia comum — com o hdr_sig legitimo por cima.
 * 64 hex MINUSCULO, e o charset importa tanto quanto o comprimento: e ele que
 * barra o '\n'. NAO reduzir isto ao `strlen != 64` do assinador_assinar_hash —
 * la o hash vem do proprio sha256_hex, aqui vem do cartao. */
static int hash_valido(const char *h) {
    if (strlen(h) != 64) return 0;
    for (const char *p = h; *p; p++)
        if (!eh_hex_min(*p)) return 0;
    return 1;
}

int formato_montar_cabecalho(char *saida, size_t max, const char *tipo_arquivo,
                             const char *coletor_id, const char *hub_id,
                             const char *fingerprint, const char *data_referencia,
                             const char *timezone_offset, const char *firmware_version,
                             const char *cliente_id, const char *site_id,
                             unsigned parte, unsigned seq_inicial,
                             const char *continua_de_hash, const char *origem) {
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
    if (!origem_valida(origem)) return -1;
    if (parte == 0 || seq_inicial == 0) return -1;
    /* "N/A" so e legitimo na parte 1 — a unica que nao continua de nada. Uma
     * parte 2+ sem cadeia e um elo faltando ja assinado: o Hub nao tem como
     * distinguir isso de uma parte perdida, e a prova sai do coletor quebrada. */
    if (parte > 1 && !continua_de_hash) return -1;
    if (continua_de_hash && !hash_valido(continua_de_hash)) return -1;

    int eh_leituras = strcmp(tipo_arquivo, "leituras") == 0;
    int eh_normal = (parte == 1 && strcmp(origem, FORMATO_ORIGEM_NORMAL) == 0);

    /* O bloco da parte fica entre firmware_version e colunas. Vazio no caso
     * normal, e e isso que mantem o dia comum identico ao de ontem.
     * 192: rotulos (58) + parte e seq_inicial a 10 digitos cada (20) + 64 hex
     * de continua_de_hash + a origem mais longa, "recuperacao_sem_ancora"
     * (22) + NUL = 165. A folga e para uma origem nova caber sem que alguem
     * tenha de refazer a conta. */
    char bloco[192];
    bloco[0] = '\0';
    if (!eh_normal) {
        int b = snprintf(bloco, sizeof bloco,
            "# parte: %u\n"
            "# seq_inicial: %u\n"
            "# continua_de_hash: %s\n"
            "# origem: %s\n",
            parte, seq_inicial,
            continua_de_hash ? continua_de_hash : "N/A", origem);
        /* Defesa, nao caminho vivo: com hash_valido() travando continua_de_hash
         * em exatos 64 hex e origem_valida() num conjunto de no maximo 22
         * bytes, o maior `b` alcancavel por uma chamada valida e 164 (rotulos
         * 58 + 20 dos dois %u a 10 digitos + 64 + 22) — sempre abaixo de 192.
         * Verificado na mao (nao ha teste que mate este `>=`, porque nao ha
         * entrada valida que o alcance): so uma origem com mais de 49
         * caracteres (50+) empurraria b para 192 ou mais — se um dia o
         * conjunto de origens crescer ate la, o teste de fronteira nasce
         * junto com a origem nova. */
        if (b < 0 || (size_t)b >= sizeof bloco) return -1;
    }

    int n = snprintf(saida, max,
        "# schema_version: %d\n"
        "# tipo_arquivo: %s\n"
        "# cliente_id: %s\n"
        "# site_id: %s\n"
        "# coletor_id: %s\n"
        "# hub_id: %s\n"
        "# coletor_pubkey_fingerprint: %s\n"
        "# data_referencia: %s\n"
        "# timezone_offset: %s\n"
        "# firmware_version: %s\n"
        "%s"
        "# colunas: %s\n%s",
        eh_normal ? 3 : 4,
        tipo_arquivo, cliente_id, site_id, coletor_id, hub_id, fingerprint,
        data_referencia, timezone_offset, firmware_version,
        bloco,
        eh_leituras ? COLUNAS_LEITURAS : COLUNAS_ALARMES,
        eh_leituras ? "# dia_anterior_hash_final: N/A\n" : "");
    if (n < 0 || (size_t)n >= max) return -1;
    return n;
}

void formato_hash_seed(const char *cabecalho_canonico, char saida[65]) {
    sha256_hex(cabecalho_canonico, strlen(cabecalho_canonico), saida);
}

/* Encadeia o hash anterior com a linha (sem o campo hash) num unico SHA-256.
 * Deixou de ser `static` na Task 8: alem do `selar` daqui, o
 * arquivo_reparar_cauda precisa dele para recalcular o elo de uma linha lida do
 * cartao (ver formato.h). formato_rodape continua a nao encadear nada — o
 * hash_final que ele imprime e o novo_hash da ultima linha.
 * Stream direto para sha256_update — sem buffer intermedio — porque um
 * buffer fixo (ex.: 1024 bytes) so e seguro enquanto nenhuma chamada
 * ultrapassar esse tamanho, um invariante que nao fica escrito em lado
 * nenhum e que uma terceira chamada poderia furar em silencio: o snprintf
 * trunca sem avisar, produzindo um hash bem formado mas sobre texto
 * incompleto. */
void formato_encadear(const char *hash_anterior, const char *linha_sem_hash,
                      char saida[65]) {
    sha256_ctx_t c;
    sha256_init(&c);
    sha256_update(&c, (const sha256_byte_t *)hash_anterior, strlen(hash_anterior));
    sha256_update(&c, (const sha256_byte_t *)linha_sem_hash, strlen(linha_sem_hash));
    sha256_hex_ctx(&c, saida);
}

/* Fecha a linha: confere que `saida` cabe ANTES de escrever novo_hash. Se
 * saida for curto demais, o chamador que ignorar o -1 nao pode herdar um
 * hash valido para uma linha que nunca foi escrita — desincronizaria a
 * cadeia. Partilhado por formato_linha_leitura e formato_linha_alarme: os
 * formatos de campo (que SAO o contrato) ficam em cada funcao, so o
 * controlo de fluxo do fecho vem para aqui. Existia em duplicado ate esta
 * revisao — o plano da Task 3 reintroduziu a ordem "encadear antes de medir
 * saida" que a revisao da Task 2 ja tinha corrigido, e teve de ser apanhado
 * a mao outra vez. Um `+66` so, em vez de dois. */
static int selar(char *saida, size_t max, const char *hash_anterior,
                 const char *sem_hash, char novo_hash[65]) {
    size_t n = strlen(sem_hash);
    if (n + 66 > max) return -1; /* linha + '|' + 64 hex + NUL */
    formato_encadear(hash_anterior, sem_hash, novo_hash);
    return snprintf(saida, max, "%s|%s", sem_hash, novo_hash);
}

int formato_linha_leitura(char *saida, size_t max, const char *hash_anterior,
                          unsigned seq, const char *timestamp, const char *sensor_id,
                          const char *area_id, const char *tipo_medida, double valor,
                          const char *unidade, const char *protocolo_origem,
                          const char *status_leitura, int cert_ver,
                          double cal_ganho, double cal_offset, char novo_hash[65]) {
    /* So sensor_id e area_id sao validados. `timestamp`, `tipo_medida`,
     * `unidade`, `protocolo_origem` e `status_leitura` entram sem
     * verificacao — um '\n' em qualquer um deles forja uma linha extra
     * (ex.: tipo_medida = "temp\n9|FORJADA" emite um registo inteiro novo).
     * Essa e a mesma assimetria de formato_montar_cabecalho (Task 1) e do
     * contrato/formato.py de referencia; nao alargar isto aqui sem alargar
     * la. Os campos nao verificados vem de config empurrada pelo Odoo, nao
     * do ADC — mas o risco e real, nao teorico. */
    if (!formato_identificador_valido(sensor_id) ||
        !formato_identificador_valido(area_id)) return -1;
    char v[32], g[32], o[32];
    fmt_valor(valor, v, sizeof v);
    fmt_coef(cal_ganho, g, sizeof g);
    fmt_coef(cal_offset, o, sizeof o);
    char sem_hash[512];
    int n = snprintf(sem_hash, sizeof sem_hash, "%u|%s|%s|%s|%s|%s|%s|%s|%s|%d|%s|%s",
                     seq, timestamp, sensor_id, area_id, tipo_medida, v, unidade,
                     protocolo_origem, status_leitura, cert_ver, g, o);
    if (n < 0 || (size_t)n >= sizeof sem_hash) return -1;
    return selar(saida, max, hash_anterior, sem_hash, novo_hash);
}

int formato_linha_alarme(char *saida, size_t max, const char *hash_anterior,
                         unsigned seq, const char *timestamp, const char *sensor_id,
                         const char *area_id, const char *tipo_medida,
                         const char *tipo_evento, const char *tipo_violacao,
                         double valor, int tem_min, double limite_min,
                         int tem_max, double limite_max, char novo_hash[65]) {
    /* So sensor_id e area_id sao validados — mesma assimetria de
     * formato_linha_leitura e do contrato/formato.py: `timestamp`,
     * `tipo_medida`, `tipo_evento` e `tipo_violacao` entram sem verificacao.
     * Nao alargar isto aqui sem alargar la. */
    if (!formato_identificador_valido(sensor_id) ||
        !formato_identificador_valido(area_id)) return -1;
    char v[32], lmin[32], lmax[32];
    fmt_valor(valor, v, sizeof v);
    if (tem_min) fmt_valor(limite_min, lmin, sizeof lmin);
    else snprintf(lmin, sizeof lmin, "%s", "\xE2\x80\x94");
    if (tem_max) fmt_valor(limite_max, lmax, sizeof lmax);
    else snprintf(lmax, sizeof lmax, "%s", "\xE2\x80\x94");
    char sem_hash[512];
    int n = snprintf(sem_hash, sizeof sem_hash, "%u|%s|%s|%s|%s|%s|%s|%s|%s|%s",
                     seq, timestamp, sensor_id, area_id, tipo_medida, tipo_evento,
                     tipo_violacao, v, lmin, lmax);
    if (n < 0 || (size_t)n >= sizeof sem_hash) return -1;
    return selar(saida, max, hash_anterior, sem_hash, novo_hash);
}

int formato_rodape(char *saida, size_t max, unsigned total, const char *hash_final,
                   const char *assinatura_b64, const char *campo_total) {
    /* Nenhum dos tres campos e validado — ao contrario das duas funcoes de
     * linha, aqui isso e seguro porque na pratica os tres sao gerados pelo
     * proprio firmware, nao digitados: `hash_final` vem de sha256_hex (hex
     * puro), `assinatura_b64` vem de base64_encode (alfabeto sem '|' nem
     * '\n') e `campo_total` e sempre um dos dois literais de formato.h
     * ("total_linhas"/"total_eventos", na declaracao desta funcao). Confirmado
     * ao forcar a mao: formato_rodape(..., "abc", "S", "total\n# hash_final:
     * FORJADO") emite uma linha "# hash_final:" forjada antes da real, e uma
     * quebra de linha na assinatura parte o rodape em dois — por isso nao
     * alargar esta funcao para aceitar texto de fora sem validar. */
    int n = snprintf(saida, max, "# %s: %u\n# hash_final: %s\n# assinatura: %s\n",
                     campo_total, total, hash_final, assinatura_b64);
    if (n < 0 || (size_t)n >= max) return -1;
    return n;
}

/* Procura a ULTIMA ocorrencia do marcador: um arquivo reaberto por engano
 * podia ter mais de um rodape, e o que vale e sempre o de baixo. */
static const char *ultima_ocorrencia(const char *texto, const char *marcador) {
    const char *achado = NULL, *p = texto;
    while ((p = strstr(p, marcador)) != NULL) { achado = p; p += strlen(marcador); }
    return achado;
}

int formato_parse_rodape(const char *texto, unsigned *total,
                         char hash_final[FORMATO_HASH_HEX]) {
    if (!texto || !total || !hash_final) return -1;

    const char *t = ultima_ocorrencia(texto, "# total_linhas: ");
    if (!t) t = ultima_ocorrencia(texto, "# total_eventos: ");
    if (!t) return -1;
    /* O ':' que strchr procura e o proprio ':' do marcador que acabou de dar
     * match -- "# total_linhas: " ja contem esse caractere, entao ele esta
     * sempre presente dentro dos bytes ja confirmados por strstr, nunca depois
     * do fim de `texto`. +2 pula ": " e pousa no primeiro digito esperado. */
    t = strchr(t, ':') + 2;
    /* strtoul sozinho aceita sinal ("-1" chega como 4294967295, "+7" como 7),
     * espacos a mais e digitos numa linha SEGUINTE (procura para a frente ate
     * achar um). Um rodape valido so traz digitos colados ao ": " -- exigir
     * que o primeiro byte ja seja digito barra os tres de uma vez, e deixa o
     * "fim == t" de uma versao anterior impossivel (sempre ha pelo menos um
     * digito quando este guard passa). */
    if (*t < '0' || *t > '9') return -1;
    char *fim = NULL;
    errno = 0;
    unsigned long v = strtoul(t, &fim, 10);
    /* strtoul SATURA em ULONG_MAX em vez de transbordar -- um total
     * astronomico (ex.: 20 digitos de "9") nao passava de 4294967295, e por
     * isso o `v > UINT_MAX` sozinho nunca disparava. E o errno == ERANGE que
     * apanha a saturacao; o `v > UINT_MAX` fica so para uma plataforma onde
     * `unsigned` for mais estreito que `unsigned long`. */
    if (*fim != '\n' || errno == ERANGE || v > UINT_MAX) return -1;

    /* Procurado a partir de `t`, e nao do inicio de `texto`: o hash TEM de vir
     * depois do total que acabou de ser lido (formato_rodape emite sempre
     * nessa ordem). Buscar do inicio do texto emparelhava um rodape truncado
     * a meio -- total NOVO escrito, hash_final ainda nao -- com o hash_final
     * do rodape ANTERIOR, e devolvia sucesso com um par que nunca existiu
     * junto: a parte seguinte semeava a cadeia no elo errado, calada. */
    const char *h = ultima_ocorrencia(t, "# hash_final: ");
    if (!h) return -1;
    h += strlen("# hash_final: ");
    /* Sem strchr nem calculo de comprimento por ponteiros: o laco para no
     * primeiro byte que nao for hex, e o NUL terminador nao e hex -- portanto
     * so se chega a ler h[64] depois de 64 bytes ja confirmados legiveis.
     * Uma versao anterior usava `nl - h` com `nl` vindo de strchr, e um `nl`
     * NULL (hash sem '\n' a seguir) virava subtracao por ponteiro NULL: UB
     * que nem sempre um sanitizador acusa. */
    for (size_t i = 0; i < FORMATO_HASH_HEX - 1; i++)
        if (!eh_hex_min(h[i])) return -1;
    if (h[FORMATO_HASH_HEX - 1] != '\n') return -1;

    memcpy(hash_final, h, FORMATO_HASH_HEX - 1);
    hash_final[FORMATO_HASH_HEX - 1] = '\0';
    *total = (unsigned)v;
    return 0;
}

int formato_parse_cabecalho_parte(const char *cabecalho, unsigned *seq_inicial,
                                  char continua_de_hash[FORMATO_HASH_HEX]) {
    if (!cabecalho || !seq_inicial || !continua_de_hash) return -1;

    /* Os rotulos levam o '\n' DA FRENTE de proposito: e o que os prende ao
     * inicio de uma linha. Sem ele bastava um valor de config com um '\n' pelo
     * meio (o formato so valida os quatro ids; firmware, tz e o fingerprint
     * entram crus) para forjar um "# continua_de_hash:" mais cedo no texto.
     *
     * A ULTIMA ocorrencia porque o bloco de parte vem depois de todos esses
     * campos: QUANDO HA BLOCO REAL, o forjado fica sempre antes dele. Num v3
     * nao ha bloco, portanto a ultima e a unica e e a forjada — e por isso que
     * quem chama nao pode tratar o 0 daqui como "isto e um v3": o semear() do
     * arquivo.c recusa um cabecalho que declare continuar de alguem sem o par
     * se ler, em vez de cair no ramo do v3. Hoje o forjado nem cabe (os quatro
     * ids e o tz_offset passam pelo config_agente.c, que recusa '\n' nos
     * campos; o firmware nem passa por ali — vem do FIRMWARE_VERSAO em tempo
     * de compilacao, sem newline para comecar — e o CABECALHO_MAX apara o
     * resto), mas a garantia esta la e nao aqui. */
    const char *c = ultima_ocorrencia(cabecalho, "\n# continua_de_hash: ");
    if (!c) return -1;
    c += strlen("\n# continua_de_hash: ");
    /* O laco para no primeiro byte que nao e hex, e o NUL nao e hex — so se
     * chega a ler c[64] depois de 64 bytes ja confirmados legiveis. E o mesmo
     * que barra o "N/A" da parte 1, que nao continua de nada. */
    for (size_t i = 0; i < FORMATO_HASH_HEX - 1; i++)
        if (!eh_hex_min(c[i])) return -1;
    if (c[FORMATO_HASH_HEX - 1] != '\n') return -1;

    const char *s = ultima_ocorrencia(cabecalho, "\n# seq_inicial: ");
    if (!s) return -1;
    s += strlen("\n# seq_inicial: ");
    /* Mesmo cuidado do parse_rodape: exigir digito COLADO ao ": " barra de uma
     * vez o sinal, os espacos a mais e os digitos de uma linha seguinte que o
     * strtoul sozinho aceitaria. */
    if (*s < '0' || *s > '9') return -1;
    char *fim = NULL;
    errno = 0;
    unsigned long v = strtoul(s, &fim, 10);
    if (*fim != '\n' || errno == ERANGE || v == 0 || v > UINT_MAX) return -1;

    memcpy(continua_de_hash, c, FORMATO_HASH_HEX - 1);
    continua_de_hash[FORMATO_HASH_HEX - 1] = '\0';
    *seq_inicial = (unsigned)v;
    return 0;
}
