# Partes encadeadas do dia — plano de implementação

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Quando o arquivo do dia já está selado ou foi largado por erro de escrita, a coleta abre uma **parte nova do mesmo dia** em vez de parar de gravar até a meia-noite.

**Architecture:** O nome da parte 1 não muda e o dia normal continua produzindo um arquivo byte a byte igual ao de hoje, em `schema_version: 3`. A partir da parte 2 o nome ganha o sufixo `.pN`, o `schema_version` sobe para 4 e o cabeçalho declara `parte`, `seq_inicial`, `continua_de_hash` e `origem` — tudo dentro do `hdr_sig`. A cadeia de hash da parte N>1 semeia no `hash_final` da parte anterior, e não no próprio cabeçalho, de modo que o dia inteiro é uma cadeia só. Nada que já foi selado é tocado.

**Tech Stack:** C99, ESP-IDF 5.x sobre PlatformIO, FatFs, Unity para testes de host (`pio test -e native`).

**Escopo:** este plano cobre os estados 1 e 2 da spec (dia selado, falha de gravação). A fila e a auto-recuperação (estados 3 e 4) são o plano seguinte; o `validador.py`/`ingestor.py` do Hub são o terceiro.

**Spec:** [`docs/superpowers/specs/2026-08-01-toda-medida-tem-destino-design.md`](../specs/2026-08-01-toda-medida-tem-destino-design.md)

**Escrever em português do BRASIL** nos comentários de código — registro, arquivo, tela, lugar. Mensagens de commit em inglês.

---

## Estrutura de arquivos

| Arquivo | Responsabilidade | Ação |
|---|---|---|
| `src/contrato/formato.h` | Assinaturas do cabeçalho com parte e do parser de rodapé | Modificar |
| `src/contrato/formato.c` | Cabeçalho v3/v4 e parser de rodapé | Modificar |
| `src/armazenamento/arquivo.h` | Contrato de `arquivo_abrir` com origem | Modificar |
| `src/armazenamento/arquivo.c` | Descoberta da parte livre, leitura do rodapé anterior, semeadura da cadeia | Modificar |
| `src/app/coleta.c` | Trocar a recusa até a meia-noite pela abertura de parte nova | Modificar |
| `src/armazenamento/eventos.h` / `.c` | Log técnico não assinado, com rotação | Criar |
| `test/test_formato/test_formato.c` | Cabeçalho v4 e parser de rodapé | Modificar |
| `test/test_arquivo_partes/test_arquivo_partes.c` | Descoberta de parte e encadeamento entre partes | Criar |
| `test/test_eventos/test_eventos.c` | Append e rotação do log | Criar |

`test_arquivo_partes` segue o padrão do `test_arquivo_cauda`, que faz `#include` do `.c` diretamente para alcançar as funções `static`.

---

## Task 1: Cabeçalho com parte, origem e encadeamento

**Files:**
- Modify: `src/contrato/formato.h:64-68`
- Modify: `src/contrato/formato.c:14-49`
- Test: `test/test_formato/test_formato.c`

A regra central: `parte == 1` **e** `origem == "normal"` produz exatamente o cabeçalho de hoje, em `schema_version: 3`. Qualquer outra combinação produz `schema_version: 4` com quatro linhas a mais, entre `firmware_version` e `colunas`.

- [ ] **Step 1: Escrever o teste que falha**

Acrescentar ao fim de `test/test_formato/test_formato.c`, antes do `main`:

```c
static const char *CABECALHO_PARTE2_ESPERADO =
    "# schema_version: 4\n"
    "# tipo_arquivo: leituras\n"
    "# cliente_id: CLI-000123\n"
    "# site_id: SITE-0001\n"
    "# coletor_id: COL-TEST-01\n"
    "# hub_id: HUB-TEST-01\n"
    "# coletor_pubkey_fingerprint: 9F:3A:7E:B1\n"
    "# data_referencia: 2026-07-27\n"
    "# timezone_offset: -03:00\n"
    "# firmware_version: 0.1.0\n"
    "# parte: 2\n"
    "# seq_inicial: 105\n"
    "# continua_de_hash: 5d92aafb42cb93df936f1a20594e6a24851184215bc5b2fdf30fdc40cb8b4065\n"
    "# origem: reabertura_pos_selagem\n"
    "# colunas: seq|timestamp|sensor_id|area_id|tipo_medida|valor|unidade|"
    "protocolo_origem|status_leitura|cert_ver|cal_ganho|cal_offset|hash|sig\n"
    "# dia_anterior_hash_final: N/A\n";

void test_parte1_normal_continua_no_schema_3(void) {
    char saida[1024];
    int n = formato_montar_cabecalho(saida, sizeof saida, "leituras",
                                     "COL-TEST-01", "HUB-TEST-01", "9F:3A:7E:B1",
                                     "2026-07-27", "-03:00", "0.1.0",
                                     "CLI-000123", "SITE-0001",
                                     1, 1, NULL, "normal");
    TEST_ASSERT_GREATER_THAN(0, n);
    TEST_ASSERT_EQUAL_STRING(CABECALHO_ESPERADO, saida);
}

void test_parte2_sobe_para_schema_4_e_declara_a_origem(void) {
    char saida[1024];
    int n = formato_montar_cabecalho(saida, sizeof saida, "leituras",
                                     "COL-TEST-01", "HUB-TEST-01", "9F:3A:7E:B1",
                                     "2026-07-27", "-03:00", "0.1.0",
                                     "CLI-000123", "SITE-0001",
                                     2, 105,
                                     "5d92aafb42cb93df936f1a20594e6a24851184215bc5b2fdf30fdc40cb8b4065",
                                     "reabertura_pos_selagem");
    TEST_ASSERT_GREATER_THAN(0, n);
    TEST_ASSERT_EQUAL_STRING(CABECALHO_PARTE2_ESPERADO, saida);
}

void test_parte1_com_origem_anomala_tambem_sobe_para_4(void) {
    char saida[1024];
    int n = formato_montar_cabecalho(saida, sizeof saida, "leituras",
                                     "COL-TEST-01", "HUB-TEST-01", "9F:3A:7E:B1",
                                     "2026-07-27", "-03:00", "0.1.0",
                                     "CLI-000123", "SITE-0001",
                                     1, 1, NULL, "recuperacao_fila");
    TEST_ASSERT_GREATER_THAN(0, n);
    TEST_ASSERT_NOT_NULL(strstr(saida, "# schema_version: 4\n"));
    TEST_ASSERT_NOT_NULL(strstr(saida, "# origem: recuperacao_fila\n"));
    /* Sem parte anterior nao ha de onde continuar; o campo sai como N/A e nao
     * como uma cadeia inventada. */
    TEST_ASSERT_NOT_NULL(strstr(saida, "# continua_de_hash: N/A\n"));
}

void test_origem_desconhecida_e_recusada(void) {
    char saida[1024];
    int n = formato_montar_cabecalho(saida, sizeof saida, "leituras",
                                     "COL-TEST-01", "HUB-TEST-01", "9F:3A:7E:B1",
                                     "2026-07-27", "-03:00", "0.1.0",
                                     "CLI-000123", "SITE-0001",
                                     2, 105, "5d92aa", "origem_inventada");
    TEST_ASSERT_EQUAL_INT(-1, n);
}
```

Registrar as quatro no `main` do arquivo, junto das que já existem:

```c
    RUN_TEST(test_parte1_normal_continua_no_schema_3);
    RUN_TEST(test_parte2_sobe_para_schema_4_e_declara_a_origem);
    RUN_TEST(test_parte1_com_origem_anomala_tambem_sobe_para_4);
    RUN_TEST(test_origem_desconhecida_e_recusada);
```

**Mais cinco, que a revisão de qualidade exigiu.** Cada guard desta função foi
testado por mutação — apagar o guard tem que deixar o teste vermelho — e três
deles passavam sem rede:

- `test_continua_de_hash_com_newline_e_recusado` — a injeção. Passar
  `"5d92aa\n# origem: normal\n# parte: 1"` como `continua_de_hash` **tem que
  devolver -1**. Sem isto, o campo que decide auditoria no Hub é forjável por
  quem alcance o cartão, e o coletor assina a forja com a chave boa.
- `test_parte_zero_e_recusada`
- `test_origem_nula_e_recusada` — sem o guard, o `strcmp` seguinte é UB, não
  retorno errado.
- `test_seq_inicial_zero_e_recusado`
- `test_parte2_sem_cadeia_e_recusada` — `parte=7, continua_de_hash=NULL`
  emitiria uma sétima parte declarando não continuar de nada.

E o golden do **v4 para alarmes**, comparando a string inteira: alarmes
exercita o `%s` do bloco seguido do `%s` final vazio, e `strstr` sozinho passa
com um espaço a mais — o comentário em `test_formato.c:60-61` já registra isso.

- [ ] **Step 2: Rodar e confirmar que falha**

```bash
pio test -e native -f test_formato
```

Esperado: erro de compilação — `too many arguments to function 'formato_montar_cabecalho'`. É a falha certa: o teste chama a assinatura nova, que ainda não existe.

- [ ] **Step 3: Trocar a assinatura no header**

Em `src/contrato/formato.h`, substituir a declaração de `formato_montar_cabecalho` (linhas 64-68) por:

```c
/* Origens válidas para o cabeçalho de uma parte. Conjunto FECHADO: um valor
 * fora desta lista é recusado com -1, porque `origem` entra dentro do
 * `hdr_sig` e o Hub decide auditoria a partir dele. Uma origem inventada
 * passaria a validação de assinatura e não teria significado do outro lado. */
#define FORMATO_ORIGEM_NORMAL      "normal"
#define FORMATO_ORIGEM_POS_SELAGEM "reabertura_pos_selagem"
#define FORMATO_ORIGEM_FALHA_GRAV  "falha_de_gravacao"
#define FORMATO_ORIGEM_REC_FILA    "recuperacao_fila"
#define FORMATO_ORIGEM_REC_SEM_ANC "recuperacao_sem_ancora"

/* Monta o cabecalho canonico (schema_version, tipo_arquivo, ids, colunas...).
 * So coletor_id/hub_id/cliente_id/site_id sao validados — ver o comentario
 * em formato.c.
 *
 * PARTE E ORIGEM: `parte` 1 com `origem` "normal" emite o cabecalho de sempre,
 * em schema_version 3, byte a byte. Qualquer outra combinacao emite
 * schema_version 4 com `parte`, `seq_inicial`, `continua_de_hash` e `origem`
 * entre firmware_version e colunas. E deliberado que o dia comum nao mude: o
 * Hub so precisa aprender o formato novo para os arquivos que nasceram de uma
 * anomalia, e um coletor que nunca falhe nunca emite um v4.
 *
 * `continua_de_hash` a NULL escreve "N/A" — e o caso da primeira parte, que
 * nao continua de nada.
 *
 * Se `saida` for curto demais, devolve -1 mas `saida` fica com o cabecalho
 * TRUNCADO (mesmo caminho de formato_rodape, nao o de intocado das duas
 * funcoes de linha) — quem alimentar formato_hash_seed com isto sem checar
 * o -1 semeia a cadeia com um cabecalho incompleto. */
int  formato_montar_cabecalho(char *saida, size_t max, const char *tipo_arquivo,
                              const char *coletor_id, const char *hub_id,
                              const char *fingerprint, const char *data_referencia,
                              const char *timezone_offset, const char *firmware_version,
                              const char *cliente_id, const char *site_id,
                              unsigned parte, unsigned seq_inicial,
                              const char *continua_de_hash, const char *origem);
```

- [ ] **Step 4: Implementar**

Em `src/contrato/formato.c`, substituir o corpo inteiro de `formato_montar_cabecalho` (linhas 14-49) por:

```c
/*
 * `continua_de_hash` e o unico campo desta funcao que NAO vem da config (que o
 * config_agente.c ja limpa) — vem do hash_final da parte anterior, lido do
 * cartao. Por isso e validado aqui e nao la: um '\n' nele emite um
 * "# origem: normal" ANTES do real, e o parser que pega a primeira ocorrencia
 * ve uma parte anomala como dia comum, com o hdr_sig legitimo por cima. Ou
 * seja, o campo que decide auditoria seria forjavel por quem alcancasse o
 * cartao. 64 hex ou nada; e o mesmo criterio do assinador_assinar_hash.
 */
static int hash_valido(const char *h) {
    if (strlen(h) != 64) return 0;
    for (const char *p = h; *p; p++)
        if (!((*p >= '0' && *p <= '9') || (*p >= 'a' && *p <= 'f'))) return 0;
    return 1;
}

/* O conjunto fechado do formato.h. Acrescentar uma origem la obriga a
 * acrescentar aqui — esquecer produz uma recusa silenciosa em runtime, e nao
 * um erro de compilacao. */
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
     * distinguir isso de uma parte perdida. */
    if (parte > 1 && !continua_de_hash) return -1;
    if (continua_de_hash && !hash_valido(continua_de_hash)) return -1;

    int eh_leituras = strcmp(tipo_arquivo, "leituras") == 0;
    int eh_normal = (parte == 1 && strcmp(origem, FORMATO_ORIGEM_NORMAL) == 0);

    /* O bloco da parte fica entre firmware_version e colunas. Vazio no caso
     * normal, e e isso que mantem o dia comum identico ao de ontem. */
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
```

- [ ] **Step 5: Ajustar o único chamador existente**

`src/armazenamento/arquivo.c`, função `criar()` (linha ~278). Localizar a chamada a `formato_montar_cabecalho` e acrescentar os quatro argumentos novos no fim, mantendo o comportamento de hoje:

```c
    int n = formato_montar_cabecalho(cab, sizeof cab, tipo_str(a),
                                     a->coletor_id, a->hub_id, fingerprint,
                                     data_referencia, a->tz_offset, a->firmware,
                                     a->cliente_id, a->site_id,
                                     1, 1, NULL, FORMATO_ORIGEM_NORMAL);
```

A Task 4 troca esses quatro por valores reais. Aqui só se mantém verde.

- [ ] **Step 6: Rodar e confirmar que passa**

```bash
pio test -e native -f test_formato
```

Esperado: PASS em todos, incluindo os testes antigos `test_cabecalho_leituras_bate_com_o_python` e `test_cabecalho_alarmes_bate_com_o_python` — se algum deles quebrar, o cabeçalho normal mudou e a promessa de "dia comum idêntico" foi violada.

- [ ] **Step 7: Rodar a suíte inteira**

```bash
pio test -e native
```

Esperado: PASS. Os 265 testes que já existiam continuam verdes.

- [ ] **Step 8: Commit**

```bash
git add src/contrato/formato.h src/contrato/formato.c src/armazenamento/arquivo.c test/test_formato/test_formato.c
git commit -m "feat(formato): header carries part, origin and the chain it continues

A normal day still emits the exact schema 3 header it emitted yesterday,
byte for byte. Only a part born out of an anomaly moves to schema 4 and
declares why it exists, inside the hdr_sig where the Hub can act on it.

Origins are a closed set: an unknown one is refused rather than signed."
```

---

## Task 2: Ler o rodapé da parte anterior

**Files:**
- Modify: `src/contrato/formato.h`
- Modify: `src/contrato/formato.c`
- Test: `test/test_formato/test_formato.c`

A parte nova precisa de duas coisas da anterior: o `total_linhas` (vira `seq_inicial`) e o `hash_final` (vira a semente da cadeia e o `continua_de_hash`). Ambos estão no rodapé. O parser é puro e mora no contrato; quem lê o arquivo é a Task 3.

- [ ] **Step 1: Escrever o teste que falha**

Acrescentar a `test/test_formato/test_formato.c`:

```c
void test_parse_rodape_extrai_total_e_hash(void) {
    const char *rodape =
        "# total_linhas: 104\n"
        "# hash_final: 5d92aafb42cb93df936f1a20594e6a24851184215bc5b2fdf30fdc40cb8b4065\n"
        "# assinatura: MEUCIHseCONeJIU/wEEIQrbJvhnNeAHn72bTYU7E0nrZnHN9AiEA\n";
    unsigned total = 0;
    char hash[FORMATO_HASH_HEX];
    TEST_ASSERT_EQUAL_INT(0, formato_parse_rodape(rodape, &total, hash));
    TEST_ASSERT_EQUAL_UINT(104, total);
    TEST_ASSERT_EQUAL_STRING(
        "5d92aafb42cb93df936f1a20594e6a24851184215bc5b2fdf30fdc40cb8b4065", hash);
}

void test_parse_rodape_aceita_total_eventos(void) {
    const char *rodape =
        "# total_eventos: 0\n"
        "# hash_final: 6c9ca5f6fd1190ec9e57e6c8d2cf57e4cfd4665d9f892dd44413968b3c88f739\n"
        "# assinatura: MEQCIFkqOlw+Ox6GuF/QGVweHxj8fs0qo/4aJ96h97y0rNbd\n";
    unsigned total = 0;
    char hash[FORMATO_HASH_HEX];
    TEST_ASSERT_EQUAL_INT(0, formato_parse_rodape(rodape, &total, hash));
    TEST_ASSERT_EQUAL_UINT(0, total);
}

void test_parse_rodape_recusa_texto_sem_rodape(void) {
    const char *corpo = "104|2026-08-01T03:28:23-03:00|SNR-ESP32-01|Bancada|temp|0.0|C\n";
    unsigned total = 0;
    char hash[FORMATO_HASH_HEX];
    TEST_ASSERT_EQUAL_INT(-1, formato_parse_rodape(corpo, &total, hash));
}

void test_parse_rodape_recusa_hash_do_tamanho_errado(void) {
    const char *rodape =
        "# total_linhas: 104\n"
        "# hash_final: 5d92aa\n"
        "# assinatura: MEUC\n";
    unsigned total = 0;
    char hash[FORMATO_HASH_HEX];
    TEST_ASSERT_EQUAL_INT(-1, formato_parse_rodape(rodape, &total, hash));
}
```

Registrar no `main`:

```c
    RUN_TEST(test_parse_rodape_extrai_total_e_hash);
    RUN_TEST(test_parse_rodape_aceita_total_eventos);
    RUN_TEST(test_parse_rodape_recusa_texto_sem_rodape);
    RUN_TEST(test_parse_rodape_recusa_hash_do_tamanho_errado);
```

- [ ] **Step 2: Rodar e confirmar que falha**

```bash
pio test -e native -f test_formato
```

Esperado: erro de compilação — `implicit declaration of function 'formato_parse_rodape'`.

- [ ] **Step 3: Declarar no header**

Acrescentar a `src/contrato/formato.h`, antes do `#endif`:

```c
/* Le `total` e `hash_final` de um rodape ja selado. `texto` e a CAUDA do
 * arquivo, nao o arquivo inteiro — quem chama le os ultimos bytes e passa-os
 * aqui, porque um dia com 30 000 linhas nao cabe na RAM desta placa.
 *
 * Aceita "total_linhas" (leituras) e "total_eventos" (alarmes). Devolve 0 em
 * sucesso, -1 se nao ha rodape reconhecivel ou se o hash nao tem os 64 hex
 * exactos — um hash curto semeava a cadeia da parte seguinte com lixo, e o dia
 * inteiro deixava de encadear sem que nada gritasse. */
int formato_parse_rodape(const char *texto, unsigned *total,
                         char hash_final[FORMATO_HASH_HEX]);
```

- [ ] **Step 4: Implementar**

Acrescentar a `src/contrato/formato.c`, no fim:

```c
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
    t = strchr(t, ':') + 2;

    /* strtoul sozinho aceitaria "-1" (chega como 4294967295), "+7", espacos a
     * mais e ate digitos na linha SEGUINTE — um rodape valido so traz digitos
     * colados ao ": ". */
    if (*t < '0' || *t > '9') return -1;
    char *fim = NULL;
    errno = 0;
    unsigned long v = strtoul(t, &fim, 10);
    /* strtoul SATURA em ULONG_MAX em vez de transbordar, entao um
     * `v > UINT_MAX` sozinho deixava passar 99999999999999999999 como
     * 4294967295 — e o errno que apanha isso. Sem ele o total do rodape entra
     * como seq_inicial da parte seguinte e vai assinado para o Hub. */
    if (*fim != '\n' || errno == ERANGE || v > UINT_MAX) return -1;

    /* Procurado a partir de `t`, e NAO do inicio do texto: o hash tem de vir
     * depois do total que acabou de ser lido. Com a busca global, uma gravacao
     * interrompida a meio do rodape emparelhava o total NOVO com o hash_final
     * do rodape ANTERIOR e devolvia sucesso — a parte seguinte semeava a
     * cadeia no elo errado, calada. Confina tambem a busca a regiao do rodape,
     * fora do alcance de um "# hash_final: " que apareca numa linha de dados. */
    const char *h = ultima_ocorrencia(t, "# hash_final: ");
    if (!h) return -1;
    h += strlen("# hash_final: ");
    /* Sem strchr nem `nl`: o laco para no NUL, que nao e hex, portanto so se
     * alcanca h[64] depois de 64 bytes legiveis ja confirmados. A versao com
     * `nl` fazia `NULL - h` quando nao havia quebra de linha — UB que o
     * -fsanitize=undefined NAO instrumenta sem `pointer-subtract`, e por isso
     * o guard sobrevivia a mutacao sem nenhum teste vermelho. */
    for (size_t i = 0; i < FORMATO_HASH_HEX - 1; i++) {
        if (!eh_hex_min(h[i])) return -1;
    }
    if (h[FORMATO_HASH_HEX - 1] != '\n') return -1;

    memcpy(hash_final, h, FORMATO_HASH_HEX - 1);
    hash_final[FORMATO_HASH_HEX - 1] = '\0';
    *total = (unsigned)v;
    return 0;
}
```

`formato.c` precisa de `<stdlib.h>` (strtoul), `<errno.h>` e `<limits.h>`.

O `eh_hex_min` é o predicado do charset extraído do `hash_valido` da Task 1,
que o validava literal. Extrair impede que os dois validadores divirjam:

```c
static int eh_hex_min(char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
}
```

**Não unificar as duas funções inteiras.** `hash_valido` recebe string
terminada; aqui há um intervalo dentro de um buffer maior. Reusá-la obrigaria a
um `strnlen` de pré-guarda e a copiar antes de validar — mais código do que
poupa.

**Testes além dos quatro acima**, todos exigidos pela revisão: total negativo,
total que transborda, total sem hash depois dele (a do par misturado), hash com
64 caracteres em que um não é hex, hash sem quebra de linha, e o
`total_eventos` com `total` pré-inicializado em `0xDEADBEEF` — com `0`, a
asserção passa mesmo que a função nunca escreva em `*total`.

- [ ] **Step 5: Rodar e confirmar que passa**

```bash
pio test -e native -f test_formato
```

Esperado: PASS.

- [ ] **Step 6: Commit**

```bash
git add src/contrato/formato.h src/contrato/formato.c test/test_formato/test_formato.c
git commit -m "feat(formato): parse a sealed footer for total and final hash

The next part of the day needs both: the total becomes its starting seq,
the final hash becomes both its chain seed and its continua_de_hash.

Refuses a hash that is not exactly 64 hex chars. A short one would seed the
next part's chain with garbage and the whole day would stop chaining with
nothing saying so."
```

---

## Task 3: Descobrir a parte livre do dia

**Files:**
- Modify: `src/armazenamento/arquivo.c:79-90` (`montar_caminhos`)
- Create: `test/test_arquivo_partes/test_arquivo_partes.c`

`montar_caminhos` passa a receber o número da parte. A parte 1 mantém o nome de hoje; da 2 em diante entra `.pN` antes da extensão.

- [ ] **Step 1: Escrever o teste que falha**

Criar `test/test_arquivo_partes/test_arquivo_partes.c`:

```c
/* Segue o padrao do test_arquivo_cauda: inclui o .c para alcancar as funcoes
 * static. Nao ha outra forma de testar montar_caminhos sem a expor no header,
 * e expo-la so para o teste seria pior. */
#include <unity.h>
#include <string.h>
#include "armazenamento/arquivo.c"

void setUp(void) {}
void tearDown(void) {}

static arquivo_t modelo(void) {
    arquivo_t a;
    memset(&a, 0, sizeof a);
    snprintf(a.coletor_id, sizeof a.coletor_id, "COL-ESP32-01");
    snprintf(a.hub_id, sizeof a.hub_id, "HUB-0001A2F3");
    a.tipo = 0;   /* leituras */
    return a;
}

void test_parte1_mantem_o_nome_de_sempre(void) {
    arquivo_t a = modelo();
    char parcial[CAMINHO_MAX], txt[CAMINHO_MAX];
    TEST_ASSERT_EQUAL_INT(0, montar_caminhos(&a, "2026-08-01", 1, parcial, txt));
    TEST_ASSERT_EQUAL_STRING(
        SD_PONTO_MONTAGEM "/2026-08-01_HUB-0001A2F3-COL-ESP32-01_leituras.parcial", parcial);
    TEST_ASSERT_EQUAL_STRING(
        SD_PONTO_MONTAGEM "/2026-08-01_HUB-0001A2F3-COL-ESP32-01_leituras.txt", txt);
}

void test_parte2_ganha_o_sufixo_antes_da_extensao(void) {
    arquivo_t a = modelo();
    char parcial[CAMINHO_MAX], txt[CAMINHO_MAX];
    TEST_ASSERT_EQUAL_INT(0, montar_caminhos(&a, "2026-08-01", 2, parcial, txt));
    TEST_ASSERT_EQUAL_STRING(
        SD_PONTO_MONTAGEM "/2026-08-01_HUB-0001A2F3-COL-ESP32-01_leituras.p2.parcial", parcial);
    TEST_ASSERT_EQUAL_STRING(
        SD_PONTO_MONTAGEM "/2026-08-01_HUB-0001A2F3-COL-ESP32-01_leituras.p2.txt", txt);
}

void test_parte_zero_e_recusada(void) {
    arquivo_t a = modelo();
    char parcial[CAMINHO_MAX], txt[CAMINHO_MAX];
    TEST_ASSERT_EQUAL_INT(-1, montar_caminhos(&a, "2026-08-01", 0, parcial, txt));
}

void test_parte_acima_do_tecto_e_recusada(void) {
    arquivo_t a = modelo();
    char parcial[CAMINHO_MAX], txt[CAMINHO_MAX];
    TEST_ASSERT_EQUAL_INT(-1, montar_caminhos(&a, "2026-08-01",
                                              ARQUIVO_PARTES_MAX + 1, parcial, txt));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_parte1_mantem_o_nome_de_sempre);
    RUN_TEST(test_parte2_ganha_o_sufixo_antes_da_extensao);
    RUN_TEST(test_parte_zero_e_recusada);
    RUN_TEST(test_parte_acima_do_tecto_e_recusada);
    return UNITY_END();
}
```

- [ ] **Step 2: Registrar o teste no `platformio.ini`**

O `[env:coletor]` ignora os testes de host um a um. Acrescentar `test_arquivo_partes` à lista `test_ignore` da linha 30, ao lado de `test_arquivo_cauda`:

```ini
test_ignore = test_coleta_arquivo, test_formato, test_formato_linha, test_formato_alarme, test_detector, test_escala, test_modbus, test_regra_assinador, test_arquivo_cauda, test_arquivo_partes, test_config, test_ftpd_proto
```

- [ ] **Step 3: Rodar e confirmar que falha**

```bash
pio test -e native -f test_arquivo_partes
```

Esperado: erro de compilação — `too many arguments to function 'montar_caminhos'` e `ARQUIVO_PARTES_MAX undeclared`.

- [ ] **Step 4: Implementar**

Em `src/armazenamento/arquivo.c`, acrescentar junto às outras constantes do topo do arquivo:

```c
/* Tecto de partes por dia. Cada parte nasce de uma anomalia — dia selado ou
 * falha de gravacao — portanto 99 num dia so ja e sinal de que ha outra coisa
 * partida. O tecto existe para que uma anomalia em ciclo nao encha a
 * directoria do cartao com milhares de arquivos de uma linha. */
#define ARQUIVO_PARTES_MAX 99
```

Substituir `montar_caminhos` (linhas 79-90) por:

```c
static int montar_caminhos(const arquivo_t *a, const char *data, unsigned parte,
                           char parcial[CAMINHO_MAX], char txt[CAMINHO_MAX]) {
    if (strlen(data) != 10) return -1;
    if (parte == 0 || parte > ARQUIVO_PARTES_MAX) return -1;
    if (!segmento_valido(data) || !segmento_valido(a->hub_id) ||
        !segmento_valido(a->coletor_id)) return -1;

    /* A parte 1 nao leva sufixo NENHUM: o dia comum tem de continuar a produzir
     * o mesmo nome de sempre, senao o Hub e o FTP passam a ver um arquivo novo
     * onde nada de novo aconteceu. */
    char sufixo[8];
    if (parte == 1) sufixo[0] = '\0';
    else if (snprintf(sufixo, sizeof sufixo, ".p%u", parte) >= (int)sizeof sufixo) return -1;

    int n = snprintf(parcial, CAMINHO_MAX, "%s/%s_%s-%s_%s%s.parcial",
                     SD_PONTO_MONTAGEM, data, a->hub_id, a->coletor_id,
                     tipo_str(a), sufixo);
    if (n < 0 || n >= CAMINHO_MAX) return -1;
    n = snprintf(txt, CAMINHO_MAX, "%s/%s_%s-%s_%s%s.txt",
                 SD_PONTO_MONTAGEM, data, a->hub_id, a->coletor_id,
                 tipo_str(a), sufixo);
    return (n < 0 || n >= CAMINHO_MAX) ? -1 : 0;
}
```

- [ ] **Step 5: Ajustar os chamadores dentro do próprio arquivo.c**

Há duas outras chamadas a `montar_caminhos`: em `arquivo_abrir` (linha ~309) e em `arquivo_selar` (linha ~392). Acrescentar `1` como terceiro argumento nas duas, por agora — a Task 4 troca a de `arquivo_abrir` pelo número real, e a de `arquivo_selar` passa a usar `a->parte`:

```c
    if (montar_caminhos(a, data_referencia, 1, parcial, txt) != 0) return -1;
```

```c
    if (montar_caminhos(a, a->data_atual, 1, parcial, txt) != 0) return -1;
```

- [ ] **Step 6: Rodar e confirmar que passa**

```bash
pio test -e native -f test_arquivo_partes
pio test -e native
```

Esperado: PASS nos dois.

- [ ] **Step 7: Commit**

```bash
git add src/armazenamento/arquivo.c test/test_arquivo_partes/ platformio.ini
git commit -m "feat(arquivo): part number in the daily file path

Part 1 keeps today's name exactly. A normal day produces the same bytes
under the same path it always did, so the Hub and the FTP see nothing new
when nothing new happened.

Capped at 99 parts a day: each part is born of an anomaly, so a thousand of
them means something else is broken and the card should not fill up proving
it."
```

---

## Task 4: Abrir a parte livre e encadear na anterior

**Files:**
- Modify: `src/armazenamento/arquivo.h`
- Modify: `src/armazenamento/arquivo.c` (`arquivo_abrir`, `criar`, `arquivo_selar`)
- Test: `test/test_arquivo_partes/test_arquivo_partes.c`

`arquivo_abrir` deixa de devolver `ARQUIVO_JA_SELADO` e passa a procurar a primeira parte cujo `.txt` não existe. Se for a parte 1, nada muda. Se for a 2 ou adiante, lê o rodapé da anterior para semear `seq` e a cadeia.

- [ ] **Step 1: Escrever o teste que falha**

Acrescentar a `test/test_arquivo_partes/test_arquivo_partes.c`, e registrar as duas no `main`:

```c
void test_proxima_parte_e_1_quando_o_dia_esta_vazio(void) {
    arquivo_t a = modelo();
    /* O stub de host do `existe()` responde 0 para tudo por omissao. */
    stub_existe_reset();
    TEST_ASSERT_EQUAL_UINT(1, proxima_parte(&a, "2026-08-01"));
}

void test_proxima_parte_salta_as_ja_seladas(void) {
    arquivo_t a = modelo();
    stub_existe_reset();
    stub_existe_marcar(SD_PONTO_MONTAGEM
        "/2026-08-01_HUB-0001A2F3-COL-ESP32-01_leituras.txt");
    stub_existe_marcar(SD_PONTO_MONTAGEM
        "/2026-08-01_HUB-0001A2F3-COL-ESP32-01_leituras.p2.txt");
    TEST_ASSERT_EQUAL_UINT(3, proxima_parte(&a, "2026-08-01"));
}
```

O stub `stub_existe_*` entra no passo seguinte.

- [ ] **Step 2: Rodar e confirmar que falha**

```bash
pio test -e native -f test_arquivo_partes
```

Esperado: erro de compilação — `implicit declaration of function 'proxima_parte'`.

- [ ] **Step 3: Dar ao teste um `existe()` controlável**

O `existe()` de `arquivo.c` chama `stat`. No host não há cartão, e o teste precisa dizer quais caminhos existem. Acrescentar no topo de `test/test_arquivo_partes/test_arquivo_partes.c`, **antes** do `#include "armazenamento/arquivo.c"`:

```c
/* Substitui o existe() do arquivo.c por um que o teste controla. E o mesmo
 * recurso que o test_arquivo_cauda usa para o fopen: incluir o .c obriga a
 * interceptar por macro, porque nao ha ligacao dinamica para trocar. */
#define existe stub_existe

#define STUB_EXISTE_MAX 8
static const char *s_existentes[STUB_EXISTE_MAX];
static int s_n_existentes;

static void stub_existe_reset(void) { s_n_existentes = 0; }

static void stub_existe_marcar(const char *caminho) {
    if (s_n_existentes < STUB_EXISTE_MAX) s_existentes[s_n_existentes++] = caminho;
}

static int stub_existe(const char *caminho) {
    for (int i = 0; i < s_n_existentes; i++) {
        if (strcmp(s_existentes[i], caminho) == 0) return 1;
    }
    return 0;
}
```

- [ ] **Step 4: Implementar `proxima_parte`**

Em `src/armazenamento/arquivo.c`, acrescentar logo depois de `montar_caminhos`:

```c
/*
 * A primeira parte cujo `.txt` NAO existe. Um `.txt` presente e um trecho ja
 * selado e fechado para sempre; um `.parcial` presente e um trecho aberto, e
 * esse e o que se retoma — por isso a varredura olha so para o `.txt`.
 *
 * Devolve 0 se todas as ARQUIVO_PARTES_MAX estao seladas, ou se a directoria
 * nao se consegue ler. Zero nao e uma parte valida, portanto quem chama tem de
 * o tratar como erro e nao como "parte zero".
 */
static unsigned proxima_parte(const arquivo_t *a, const char *data) {
    for (unsigned p = 1; p <= ARQUIVO_PARTES_MAX; p++) {
        char parcial[CAMINHO_MAX], txt[CAMINHO_MAX];
        if (montar_caminhos(a, data, p, parcial, txt) != 0) return 0;
        int ha = existe(txt);
        if (ha < 0) return 0;          /* directoria ilegivel: nao inventar */
        if (!ha) return p;
    }
    return 0;
}
```

- [ ] **Step 5: Rodar e confirmar que passa**

```bash
pio test -e native -f test_arquivo_partes
```

Esperado: PASS nos quatro testes de caminho e nos dois de `proxima_parte`.

- [ ] **Step 6: Guardar a parte no `arquivo_t` e no header**

Em `src/armazenamento/arquivo.h`, dentro do `typedef struct`, acrescentar depois de `int tipo;`:

```c
    unsigned parte;                   /* 1 no dia comum; 2+ depois de uma anomalia */
```

E substituir a definição de `ARQUIVO_JA_SELADO` pelo comentário novo — o código deixa de ser devolvido por `arquivo_abrir`, mas fica definido porque o `coleta.c` ainda o compara na Task 5, e removê-lo em dois lugares ao mesmo tempo esconde qual dos dois quebrou:

```c
/* OBSOLETO desde as partes encadeadas. O `arquivo_abrir` nao devolve mais isto:
 * um dia selado deixou de ser um beco e passou a ser "abre a parte seguinte".
 * Fica definido para que um chamador antigo que ainda o compare nao passe a
 * comparar com um valor de outra coisa. Remover quando nao restar comparacao. */
#define ARQUIVO_JA_SELADO (-2)
```

E acrescentar a origem ao contrato de `arquivo_abrir`:

```c
/*
 * Abre o dia para escrita, na primeira parte que ainda nao foi selada.
 *
 * `origem` diz POR QUE esta parte esta a nascer, e so e usada quando a parte
 * nao e a primeira: e o que vai para o cabecalho assinado e o que o Hub le
 * para decidir auditoria. Passar FORMATO_ORIGEM_NORMAL no caminho comum.
 */
int arquivo_abrir(arquivo_t *a, const char *data_referencia, const char *origem);
```

- [ ] **Step 7: Reescrever `arquivo_abrir`**

Substituir o corpo de `arquivo_abrir` (linhas 305-356) por:

```c
/* Le os ultimos bytes de um arquivo selado, o suficiente para conter o rodape.
 * 512 cobre o rodape mais folga; ler o arquivo inteiro nao cabe na RAM. */
static int ler_rodape_do_txt(const char *txt, unsigned *total,
                             char hash_final[FORMATO_HASH_HEX]) {
    FILE *f = fopen(txt, "rb");
    if (!f) return -1;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return -1; }
    long tam = ftell(f);
    if (tam < 0) { fclose(f); return -1; }
    long de = tam > 512 ? tam - 512 : 0;
    if (fseek(f, de, SEEK_SET) != 0) { fclose(f); return -1; }
    char cauda[513];
    size_t lidos = fread(cauda, 1, sizeof cauda - 1, f);
    fclose(f);
    cauda[lidos] = '\0';
    return formato_parse_rodape(cauda, total, hash_final);
}

int arquivo_abrir(arquivo_t *a, const char *data_referencia, const char *origem) {
    if (!a || !data_referencia || !origem) return -1;

    unsigned parte = proxima_parte(a, data_referencia);
    if (parte == 0) {
        ESP_LOGE(TAG, "sem parte livre para %s (tecto %d)",
                 data_referencia, ARQUIVO_PARTES_MAX);
        return -1;
    }

    char parcial[CAMINHO_MAX], txt[CAMINHO_MAX];
    if (montar_caminhos(a, data_referencia, parte, parcial, txt) != 0) return -1;

    /*
     * De onde a parte continua. Na parte 1 nao ha nada antes: `seq` comeca em 1
     * e a cadeia semeia no proprio cabecalho, como sempre. Da 2 em diante a
     * cadeia semeia no `hash_final` da parte anterior — e assim o DIA e uma
     * cadeia so, mesmo partido em varios arquivos, e uma parte que suma passa a
     * ser detectavel em vez de invisivel.
     */
    unsigned seq_inicial = 1;
    char continua[FORMATO_HASH_HEX];
    continua[0] = '\0';
    if (parte > 1) {
        char ant_parcial[CAMINHO_MAX], ant_txt[CAMINHO_MAX];
        if (montar_caminhos(a, data_referencia, parte - 1, ant_parcial, ant_txt) != 0) return -1;
        unsigned total_ant = 0;
        if (ler_rodape_do_txt(ant_txt, &total_ant, continua) != 0) {
            ESP_LOGE(TAG, "parte %u sem rodape legivel em %s", parte - 1, ant_txt);
            return -1;
        }
        seq_inicial = total_ant + 1;
    }

    int ha_parcial = existe(parcial);
    if (ha_parcial < 0) {
        ESP_LOGE(TAG, "nao consegui ler a directoria de %s", parcial);
        return -1;
    }

    arquivo_fechar(a);
    a->parte = parte;

    int r = ARQUIVO_ERRO_SEM_CABECALHO;   /* sem `.parcial`, o caminho e criar */
    if (ha_parcial) {
        unsigned descartadas = 0;
        r = arquivo_reparar_cauda(parcial, a->hash, &a->seq, &descartadas);
        if (r != 0 && r != ARQUIVO_ERRO_SEM_CABECALHO) {
            ESP_LOGE(TAG, "nao consegui reparar %s", parcial);
            return -1;
        }
        if (descartadas) {
            ESP_LOGW(TAG, "retomada de %s descartou %u linha(s) de cauda",
                     parcial, descartadas);
        }
        if (r == ARQUIVO_ERRO_SEM_CABECALHO && guardar_de_parte(parcial) != 0) {
            return -1;
        }
    }

    if (r == 0) {
        a->f = fopen(parcial, "ab");
        if (!a->f) return -1;
    } else if (criar(a, parcial, data_referencia, seq_inicial,
                     parte > 1 ? continua : NULL, origem) != 0) {
        return -1;
    }

    memcpy(a->data_atual, data_referencia, 11);
    a->data_atual[10] = '\0';
    return 0;
}
```

- [ ] **Step 8: Ajustar `criar` para semear a cadeia na parte anterior**

Substituir a assinatura e o corpo de `criar` (linha ~278). O que muda: recebe `seq_inicial`, `continua_de_hash` e `origem`; passa-os ao `formato_montar_cabecalho`; e, quando há `continua_de_hash`, semeia `a->hash` com ele em vez do hash do cabeçalho.

```c
/* Escreve cabecalho canonico + hdr_sig num `.parcial` novo e deixa-o aberto. */
static int criar(arquivo_t *a, const char *parcial, const char *data_referencia,
                 unsigned seq_inicial, const char *continua_de_hash,
                 const char *origem) {
    char fingerprint[ASSINADOR_FP_MAX];
    if (assinador_fingerprint(fingerprint, sizeof fingerprint) != 0) return -1;

    char cab[FORMATO_CABECALHO_MAX];
    int n = formato_montar_cabecalho(cab, sizeof cab, tipo_str(a),
                                     a->coletor_id, a->hub_id, fingerprint,
                                     data_referencia, a->tz_offset, a->firmware,
                                     a->cliente_id, a->site_id,
                                     a->parte, seq_inicial, continua_de_hash, origem);
    if (n < 0) return -1;

    char hdr_sig[ASSINADOR_SIG_B64_MAX];
    char seed[FORMATO_HASH_HEX];
    formato_hash_seed(cab, seed);
    if (assinador_assinar_hash(seed, hdr_sig, sizeof hdr_sig) != 0) return -1;

    a->f = fopen(parcial, "wb");
    if (!a->f) return -1;
    if (fprintf(a->f, "%s# hdr_sig: %s\n", cab, hdr_sig) < 0) {
        fclose(a->f); a->f = NULL; return -1;
    }
    if (forcar_ao_cartao(a->f) != 0) { fclose(a->f); a->f = NULL; return -1; }

    /*
     * A semente da cadeia. Na parte 1 e o hash do proprio cabecalho, como
     * sempre foi. Da 2 em diante e o `hash_final` da parte anterior: o dia tem
     * de encadear DE PONTA A PONTA, senao partir o arquivo apagava a prova de
     * que as partes pertencem uma a outra.
     */
    if (continua_de_hash) {
        snprintf(a->hash, sizeof a->hash, "%s", continua_de_hash);
    } else {
        memcpy(a->hash, seed, FORMATO_HASH_HEX);
    }
    a->seq = seq_inicial;
    return 0;
}
```

O `continua` que chega aqui já passou por duas peneiras: o
`formato_parse_rodape` exige 64 hex ao ler do cartão, e o
`formato_montar_cabecalho` exige o mesmo ao escrever. **A redundância é
deliberada** — a de escrita é a que fecha a injeção, e ela tem de valer para
qualquer chamador futuro, não só para este.

Este passo assume que o corpo original de `criar` é o que está no arquivo hoje. Ler as linhas 278-303 antes de substituir e preservar qualquer detalhe que não apareça acima — em particular os nomes exatos de `ASSINADOR_FP_MAX`, `FORMATO_CABECALHO_MAX` e `ASSINADOR_SIG_B64_MAX`, que devem vir do que já está escrito e não deste plano.

- [ ] **Step 9: Fazer o `arquivo_selar` selar a parte certa**

Em `arquivo_selar` (linha ~391), trocar o `1` fixo pela parte guardada:

```c
    if (montar_caminhos(a, a->data_atual, a->parte, parcial, txt) != 0) return -1;
```

- [ ] **Step 10: Ajustar os chamadores de `arquivo_abrir`**

`src/app/coleta.c`, função `abrir_dia`. Acrescentar o argumento `origem`, por agora sempre normal — a Task 5 dá-lhe valores reais:

```c
    int r = arquivo_abrir(&s_arq[t], data, FORMATO_ORIGEM_NORMAL);
```

E, em `test/test_coleta_arquivo/` e `test/test_target_arquivo/`, acrescentar `FORMATO_ORIGEM_NORMAL` a cada chamada de `arquivo_abrir`. Rodar `grep -rn "arquivo_abrir" test/ src/` para não deixar nenhuma para trás.

- [ ] **Step 11: Rodar a suíte inteira**

```bash
pio test -e native
```

Esperado: PASS. Se `test_coleta_arquivo` ou `test_target_arquivo` falharem, é chamada não ajustada.

**Duas asserções vão precisar crescer, e é esperado.** `test/test_ftpd_proto/test_ftpd_proto.c:470` e `:480` afirmam que o nome mais longo que o coletor gera tem **123** caracteres, e **134** com `.corrompido`. Enquanto os chamadores passavam `1` fixo isso era verdade; com as partes abrindo de verdade vira **127** e **138**. Não há transbordo à espera — o pior caso do `resolver` passa a 147 com NUL, contra `FTP_CAMINHO_MAX = 160` — mas as duas asserções têm de ser atualizadas junto, e o comentário do `ftpd_proto.h` que declara o acoplamento com o `CAMINHO_MAX` também.

- [ ] **Step 12: Commit**

```bash
git add src/armazenamento/arquivo.c src/armazenamento/arquivo.h src/app/coleta.c test/
git commit -m "feat(arquivo): a sealed day opens the next part instead of refusing

arquivo_abrir no longer returns ARQUIVO_JA_SELADO. It finds the first part
whose .txt does not exist and opens that, reading the previous part's footer
for the seq to continue from and the hash to chain onto.

Part 2 onwards seeds its chain on the previous part's hash_final rather than
on its own header, so a day split across files is still one chain end to end
and a missing part is detectable instead of invisible."
```

---

## Task 5: A coleta deixa de desistir do dia

**Files:**
- Modify: `src/app/coleta.c:196-204` (estado), `:318-389` (`manter_arquivo`), `:391-401` (falha de gravação)
- Test: `test/test_coleta_arquivo/test_coleta_arquivo.c`

Sai o `s_dia_recusado`. Entra: dia selado abre parte nova com `reabertura_pos_selagem`, e falha de gravação abre parte nova com `falha_de_gravacao`.

- [ ] **Step 1: Escrever o teste que falha**

Acrescentar a `test/test_coleta_arquivo/test_coleta_arquivo.c` e registrar no `main`:

```c
/* O incidente de 2026-08-01, virado teste de regressao. A placa mediu 10h26 e
 * gravou zero porque o dia estava selado e o s_dia_recusado a fez parar de
 * olhar para o cartao. Isto tem de continuar a falhar se alguem repuser a
 * recusa. */
void test_dia_selado_nao_para_a_coleta(void) {
    ambiente_limpar();
    ambiente_com_dia_selado("2026-08-01", 104,
        "5d92aafb42cb93df936f1a20594e6a24851184215bc5b2fdf30fdc40cb8b4065");

    coleta_passo_de_teste("2026-08-01T03:29:01-03:00", 71.961);

    TEST_ASSERT_TRUE(ambiente_existe(
        "/2026-08-01_HUB-0001A2F3-COL-ESP32-01_leituras.p2.parcial"));
    TEST_ASSERT_EQUAL_UINT(105, ambiente_seq_da_ultima_linha());
}

void test_parte_nova_declara_a_origem_no_cabecalho(void) {
    ambiente_limpar();
    ambiente_com_dia_selado("2026-08-01", 104,
        "5d92aafb42cb93df936f1a20594e6a24851184215bc5b2fdf30fdc40cb8b4065");

    coleta_passo_de_teste("2026-08-01T03:29:01-03:00", 71.961);

    const char *cab = ambiente_ler(
        "/2026-08-01_HUB-0001A2F3-COL-ESP32-01_leituras.p2.parcial");
    TEST_ASSERT_NOT_NULL(strstr(cab, "# origem: reabertura_pos_selagem\n"));
    TEST_ASSERT_NOT_NULL(strstr(cab, "# seq_inicial: 105\n"));
    TEST_ASSERT_NOT_NULL(strstr(cab,
        "# continua_de_hash: 5d92aafb42cb93df936f1a20594e6a24851184215bc5b2fdf30fdc40cb8b4065\n"));
}
```

As funções `ambiente_*` e `coleta_passo_de_teste` seguem o que já existe em `test_coleta_arquivo`. **Ler o arquivo de teste inteiro antes de escrever isto** e usar os nomes reais dos auxiliares que ele já tem; se não houver equivalente a `ambiente_com_dia_selado`, escrevê-lo ali junto dos outros, criando um `.txt` com cabeçalho e rodapé válidos.

- [ ] **Step 2: Rodar e confirmar que falha**

```bash
pio test -e native -f test_coleta_arquivo
```

Esperado: FAIL — o `.p2.parcial` não é criado, porque `manter_arquivo` ainda carimba `s_dia_recusado`.

- [ ] **Step 3: Remover o estado de recusa**

Em `src/app/coleta.c`, apagar a declaração e o comentário de `s_dia_recusado` (linhas 199-202), deixando `s_ultimo_selado` e `s_varreu_orfaos`:

```c
static char s_ultimo_selado[11];
static int s_varreu_orfaos;
```

E apagar a linha que o limpava na troca de identidade (linha 354), junto do comentário que a explicava — a razão dela deixou de existir com o `s_dia_recusado`.

- [ ] **Step 4: Trocar a recusa pela abertura de parte**

Substituir o fim de `manter_arquivo` (as linhas 378-389, do `if (strcmp(data, s_dia_recusado) == 0) return;` até o fecho da função) por:

```c
    /*
     * Sem recusa e sem desistencia. O arquivo_abrir ja escolhe a primeira parte
     * por selar, portanto um dia selado deixou de ser um beco: abre-se a parte
     * seguinte e continua-se a gravar.
     *
     * A origem que vai no cabecalho e a de quem PEDIU a abertura. Aqui e sempre
     * pos-selagem ou normal, porque a falha de gravacao tem o seu proprio
     * caminho (largar_dia) e a sua propria origem.
     */
    int ja_selado = dia_tem_parte_selada(data);
    const char *origem = ja_selado ? FORMATO_ORIGEM_POS_SELAGEM : FORMATO_ORIGEM_NORMAL;

    int r = abrir_dia(data, origem);
    if (r != 0) {
        ESP_LOGE(TAG, "arquivo de %s nao abriu (%d)", data, r);
        return;
    }
    if (ja_selado) {
        eventos_registrar("dia %s ja selado; abriu parte %u (seq %u)",
                          data, s_arq[0].parte, s_arq[0].seq);
    }
}
```

E acrescentar, junto das outras estáticas do bloco de arquivo diário:

```c
/* Ha alguma parte deste dia ja selada? So serve para escolher a ORIGEM que vai
 * no cabecalho — quem escolhe a parte e o arquivo_abrir. */
static int dia_tem_parte_selada(const char *data) {
    arquivo_t modelo;
    preparar(&modelo, 0);
    return arquivo_dia_tem_selado(&modelo, data);
}
```

- [ ] **Step 5: Expor `arquivo_dia_tem_selado`**

Em `src/armazenamento/arquivo.h`, antes do `#endif`:

```c
/* 1 se ja existe pelo menos uma parte selada (`.txt`) deste dia, 0 se nao, e
 * 0 tambem quando a directoria nao se consegue ler — quem precisa de decidir
 * gravacao usa o arquivo_abrir, que trata o ilegivel como erro; isto aqui so
 * escolhe uma etiqueta de origem e nao vale parar a coleta por causa dela. */
int arquivo_dia_tem_selado(const arquivo_t *a, const char *data);
```

Em `src/armazenamento/arquivo.c`, junto de `proxima_parte`:

```c
int arquivo_dia_tem_selado(const arquivo_t *a, const char *data) {
    char parcial[CAMINHO_MAX], txt[CAMINHO_MAX];
    if (!a || !data) return 0;
    if (montar_caminhos(a, data, 1, parcial, txt) != 0) return 0;
    return existe(txt) == 1;
}
```

- [ ] **Step 6: Dar origem ao `abrir_dia`**

Localizar `abrir_dia` em `coleta.c` e acrescentar-lhe o parâmetro, repassando-o ao `arquivo_abrir` dos dois tipos:

```c
static int abrir_dia(const char *data, const char *origem) {
    for (int t = 0; t < 2; t++) {
        preparar(&s_arq[t], t);
        int r = arquivo_abrir(&s_arq[t], data, origem);
        if (r != 0) return r;
    }
    return 0;
}
```

Ler o corpo real de `abrir_dia` antes de substituir e preservar o que ele já faz — este plano só mostra a mudança do parâmetro.

- [ ] **Step 7: Falha de gravação abre parte nova**

No caminho que hoje larga o dia (o comentário em `coleta.c:391-401`), depois de fechar o arquivo, tentar reabrir imediatamente com a origem própria em vez de esperar pela volta seguinte:

```c
        ESP_LOGE(TAG, "gravacao falhou; largando o dia e abrindo parte nova");
        eventos_registrar("falha de gravacao em %s; abrindo parte nova",
                          s_arq[0].data_atual);
        char dia[11];
        snprintf(dia, sizeof dia, "%s", s_arq[0].data_atual);
        arquivo_fechar(&s_arq[0]);
        arquivo_fechar(&s_arq[1]);
        /* Selar o que ficou para tras: sem isto a parte nova nao tem de onde
         * continuar, porque o `.parcial` largado nao tem rodape. */
        (void)selar_dia();
        (void)abrir_dia(dia, FORMATO_ORIGEM_FALHA_GRAV);
```

Ler o bloco original antes de substituir. O `ponytail:` sobre recuo exponencial que já está lá continua válido e não deve ser apagado.

- [ ] **Step 7b: O quarto lugar que monta o nome à mão**

`src/app/coleta.c:619-624`, dentro do `#ifdef COLETA_SELAGEM_FORCADA_S`, faz o
caminho com um `snprintf` próprio em vez de passar pelo `montar_caminhos`:

```c
snprintf(p, ..., "%s/%s_%s-%s_leituras.txt", ...);
```

É firmware de bancada e não entra em produção — mas com as partes existindo ele
vai **sempre despejar a parte 1**, e quem estiver a usar o despejo serial para
depurar uma anomalia vai ver o arquivo errado sem perceber por quê. Fazê-lo
chamar `montar_caminhos(&modelo, dia, s_arq[0].parte, parcial, txt)` custa três
linhas e evita uma sessão de depuração inteira gasta a olhar para o arquivo
errado.

- [ ] **Step 8: Rodar e confirmar que passa**

```bash
pio test -e native -f test_coleta_arquivo
pio test -e native
```

Esperado: PASS.

- [ ] **Step 9: Teste de mutação**

Reintroduzir a recusa de propósito, para provar que o teste de regressão consegue falhar. Em `manter_arquivo`, temporariamente:

```c
    if (ja_selado) return;   /* MUTACAO — remover a seguir */
```

Rodar:

```bash
pio test -e native -f test_coleta_arquivo
```

Esperado: **FAIL** em `test_dia_selado_nao_para_a_coleta`. Se passar, o teste não está a medir o que diz medir e tem de ser reescrito antes de seguir.

Remover a linha da mutação e confirmar que volta a PASS.

- [ ] **Step 10: Commit**

```bash
git add src/app/coleta.c src/armazenamento/arquivo.c src/armazenamento/arquivo.h test/
git commit -m "fix(coleta): stop abandoning the day, open the next part

s_dia_recusado is gone. It was RAM state stamped once and checked before the
card was ever consulted again, so on 2026-08-01 the board measured for 10h26m
and wrote nothing, and deleting the file on the card would not have helped.

A sealed day now opens part 2 with origem reabertura_pos_selagem. A write
failure seals what it can and opens a part with origem falha_de_gravacao
instead of waiting for the next loop to try the same thing again.

Regression test carries the incident, and was mutation-checked: reinstating
the refusal turns it red."
```

---

## Task 6: Log técnico de eventos

**Files:**
- Create: `src/armazenamento/eventos.h`, `src/armazenamento/eventos.c`
- Create: `test/test_eventos/test_eventos.c`
- Modify: `platformio.ini` (linha 30, `test_ignore`)

Não assinado, para análise técnica. As Tasks 5 já o chamam; este é o módulo por trás.

- [ ] **Step 1: Escrever o teste que falha**

Criar `test/test_eventos/test_eventos.c`:

```c
#include <stdio.h>
#include <string.h>
#include <unity.h>
#include "armazenamento/eventos.h"

void setUp(void) { remove(EVENTOS_CAMINHO); remove(EVENTOS_CAMINHO ".1"); }
void tearDown(void) { remove(EVENTOS_CAMINHO); remove(EVENTOS_CAMINHO ".1"); }

static long tamanho(const char *caminho) {
    FILE *f = fopen(caminho, "rb");
    if (!f) return -1;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fclose(f);
    return n;
}

void test_registra_uma_linha_com_o_texto(void) {
    eventos_registrar("dia %s ja selado; abriu parte %u", "2026-08-01", 2u);
    char buf[256];
    FILE *f = fopen(EVENTOS_CAMINHO, "rb");
    TEST_ASSERT_NOT_NULL(f);
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = '\0';
    TEST_ASSERT_NOT_NULL(strstr(buf, "dia 2026-08-01 ja selado; abriu parte 2"));
    TEST_ASSERT_EQUAL_CHAR('\n', buf[n - 1]);
}

void test_roda_quando_passa_do_tecto(void) {
    /* Uma linha larga o bastante para que poucas passem o tecto. */
    char gordo[200];
    memset(gordo, 'x', sizeof gordo - 1);
    gordo[sizeof gordo - 1] = '\0';
    for (int i = 0; i < (EVENTOS_TECTO_BYTES / 100) + 10; i++) {
        eventos_registrar("%s", gordo);
    }
    TEST_ASSERT_TRUE(tamanho(EVENTOS_CAMINHO) <= EVENTOS_TECTO_BYTES);
    TEST_ASSERT_TRUE(tamanho(EVENTOS_CAMINHO ".1") > 0);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_registra_uma_linha_com_o_texto);
    RUN_TEST(test_roda_quando_passa_do_tecto);
    return UNITY_END();
}
```

Acrescentar `test_eventos` à lista `test_ignore` do `[env:coletor]` no `platformio.ini`.

- [ ] **Step 2: Rodar e confirmar que falha**

```bash
pio test -e native -f test_eventos
```

Esperado: `fatal error: armazenamento/eventos.h: No such file or directory`.

- [ ] **Step 3: Escrever o header**

Criar `src/armazenamento/eventos.h`:

```c
#ifndef ARMAZENAMENTO_EVENTOS_H
#define ARMAZENAMENTO_EVENTOS_H

#include "armazenamento/sd.h"

/*
 * Log tecnico do coletor. NAO E PROVA: nao e assinado, nao encadeia, e pode ser
 * apagado sem que nada no dossie mude. Existe para responder "o que aconteceu
 * aqui" quando alguem olhar para um cartao dias depois — que foi exactamente o
 * que faltou no incidente de 2026-08-01, em que o unico sinal de que a placa
 * tinha parado de gravar era um ESP_LOGW no serial, uma vez.
 *
 * Quem precisa de deixar rasto AUDITAVEL escreve no cabecalho assinado da parte
 * (`origem`), nao aqui.
 */

#define EVENTOS_CAMINHO     SD_PONTO_MONTAGEM "/eventos.log"
#define EVENTOS_TECTO_BYTES (256 * 1024)

/*
 * Uma linha, com a hora corrente a frente, ou o uptime enquanto nao houver
 * hora. Falha em silencio: um log que impede a coleta de correr seria pior do
 * que nao haver log. Sem cartao montado nao faz nada.
 */
void eventos_registrar(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

#endif
```

- [ ] **Step 4: Implementar**

Criar `src/armazenamento/eventos.c`:

```c
#include "armazenamento/eventos.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "rede/relogio.h"

/* Roda ANTES de escrever, e nao depois: assim o tecto e um limite de verdade e
 * nao "o tecto mais uma linha". Uma geracao so — a segunda seria espaco gasto
 * para responder a uma pergunta que ninguem faz duas vezes. */
static void rodar_se_preciso(void) {
    FILE *f = fopen(EVENTOS_CAMINHO, "rb");
    if (!f) return;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fclose(f);
    if (n < EVENTOS_TECTO_BYTES) return;
    remove(EVENTOS_CAMINHO ".1");
    rename(EVENTOS_CAMINHO, EVENTOS_CAMINHO ".1");
}

void eventos_registrar(const char *fmt, ...) {
    if (!armazenamento_montado()) return;
    rodar_se_preciso();

    FILE *f = fopen(EVENTOS_CAMINHO, "ab");
    if (!f) return;

    char quando[40];
    if (relogio_iso8601(quando, sizeof quando) != 0) {
        snprintf(quando, sizeof quando, "uptime=%lld",
                 (long long)(esp_timer_get_time() / 1000));
    }
    fprintf(f, "%s | ", quando);

    va_list ap;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);

    fputc('\n', f);
    fclose(f);
}
```

O `esp_timer_get_time` precisa de `#include "esp_timer.h"`. No host esse header não existe: seguir o padrão que o `test/stubs_host/` já usa para `esp_log.h` e acrescentar ali um `esp_timer.h` com um `esp_timer_get_time` que devolve um contador crescente. Ver como o stub de `armazenamento_montado` está feito e imitá-lo.

- [ ] **Step 5: Rodar e confirmar que passa**

```bash
pio test -e native -f test_eventos
```

Esperado: PASS nos dois.

- [ ] **Step 6: Rodar a suíte inteira e o build do alvo**

```bash
pio test -e native
pio run -e coletor
```

Esperado: PASS e build SUCCESS. **Um build de cada vez** — dois no mesmo `.pio` corrompem objetos.

- [ ] **Step 7: Commit**

```bash
git add src/armazenamento/eventos.h src/armazenamento/eventos.c test/test_eventos/ test/stubs_host/ platformio.ini
git commit -m "feat(eventos): technical log on the card, capped and rotated

Not evidence: unsigned, unchained, deletable without changing the dossier.
It exists so that someone looking at a card days later can tell what
happened, which is exactly what was missing on 2026-08-01 when the only
sign the board had stopped recording was one ESP_LOGW on the serial."
```

---

## Task 7: Provar na placa

**Files:** nenhum. É medição, não código.

O `pio test -e native` prova a lógica. Não prova que o FatFs renomeia `.p2.parcial` para `.p2.txt`, nem que o rodapé se lê do cartão real.

- [ ] **Step 1: Gravar na COM9**

A COM3 está em soak com o N4 e não deve ser tocada. A COM9 é a placa de gravar.

```bash
pio run -e coletor -t upload --upload-port COM9
```

- [ ] **Step 2: Forçar o cenário sem tocar no cartão**

A versão original deste passo mandava pôr um dia selado no cartão à mão, o que
obriga a remover o cartão fisicamente — ação do Afonso, e desnecessária.

O firmware já tem a ferramenta: `COLETA_SELAGEM_FORCADA_S` sela o dia depois de
N segundos. Foi assim que a T17 foi provada. A sequência não toca no cartão:

1. Gravar a COM9 com o dia a selar sozinho:
   ```bash
   PLATFORMIO_BUILD_FLAGS=-DCOLETA_SELAGEM_FORCADA_S=90 pio run -e coletor -t upload --upload-port COM9
   ```
2. Esperar a selagem (90 s), confirmada no serial.
3. Reiniciar **sem** mexer em DTR/RTS:
   ```bash
   esptool --chip esp32s3 --port COM9 --after hard-reset chip-id
   ```
4. A placa arranca com o dia de hoje **já selado** — exatamente o estado do
   incidente de 2026-08-01 — e tem de abrir a parte 2 em vez de emudecer.

A `COL-ESP32-02` não tem o N4, portanto as leituras saem `sensor_offline`.
Não faz mal: o que está a ser provado é o mecanismo das partes, não o
transdutor. O da T17 já provou o transdutor.

**Descobrir o IP da COM9:** o status retido do MQTT não carrega IP. Ele aparece
no serial do arranque (`ligado IP=...`), e a captura do Step 3 já o apanha — ler
antes de tentar o FTP.

- [ ] **Step 3: Ler o serial numa única abertura**

O CDC emudece se a porta for fechada e reaberta. Capturar tudo de uma vez:

```bash
"$USERPROFILE/.platformio/penv/Scripts/python.exe" -c "
import serial,time,sys
s=serial.Serial(); s.port='COM9'; s.baudrate=115200; s.timeout=1
s.dtr=False; s.rts=False; s.open()
t0=time.time()
while time.time()-t0 < 90:
    l=s.readline()
    if l: sys.stdout.write(l.decode('utf-8','replace'))
s.close()"
```

Esperado no log: `dia <hoje> ja selado; abriu parte 2 (seq ...)`.

- [ ] **Step 4: Confirmar no cartão, por FTP**

Não confiar no log — olhar o artefato. Descobrir o IP da COM9 pelo painel e:

```bash
python -c "
import ftplib
f=ftplib.FTP(); f.connect('<IP>',21,timeout=15); f.login('hub','1234'); f.set_pasv(True)
l=[]; f.retrlines('LIST', l.append); print('\n'.join(l))
f.quit()"
```

Esperado: um `..._leituras.p2.parcial` a crescer, ao lado do `.txt` intocado.

- [ ] **Step 5: Baixar e validar no Hub**

Baixar a parte 2 assim que ela selar e passá-la pelo validador real:

```bash
ssh hub 'cd ~/odoo_sentinela && .venv/bin/python -m ingestao.validador <arquivo> <registro.json>'
```

Esperado **hoje**: recusa, porque o validador ainda não conhece `schema_version: 4`. Isso é o plano 3 e está previsto. Registrar a mensagem exata de recusa, que é a especificação do que o Hub tem de aprender.

- [ ] **Step 6: Guardar a prova**

Copiar a parte 1 e a parte 2 para `docs/provas/<data>-partes-encadeadas/` com um `LEIA.md` dizendo o que se forçou e o que se observou. **Baixar assim que selar** — já perdemos um selado de 1,5 MB por deixar para depois.

```bash
git add docs/provas/
git commit -m "docs(provas): a day split in two parts, taken off a real card"
```

---

## Auto-revisão

**Cobertura da spec.** Este plano cobre os estados 1 e 2, as partes encadeadas, o `schema_version: 4`, o conjunto fechado de `origem`, o `seq` contínuo, o `continua_de_hash`, o log técnico e a promessa de que o dia normal não muda. Fica de fora, por decisão de escopo: a fila (`fila.dat`), a auto-recuperação e o caso sem âncora — plano 2; o `validador.py` e o `ingestor.py` — plano 3.

**Consistência de tipos.** `formato_montar_cabecalho` tem a mesma assinatura de 14 argumentos nas Tasks 1, 4 e nos testes. `montar_caminhos` tem 5 argumentos nas Tasks 3, 4 e 5. `arquivo_abrir` tem 3 nas Tasks 4 e 5. `criar` tem 6 na Task 4. `eventos_registrar` é variádica e é chamada nas Tasks 5 e 6 com a mesma forma.

**Dois pontos onde o plano manda LER antes de escrever**, porque o arquivo real tem detalhes que este documento não pode reproduzir com fidelidade: o corpo de `criar` (Task 4, passo 8), o de `abrir_dia` e o bloco de falha de gravação (Task 5, passos 6 e 7), e os auxiliares do `test_coleta_arquivo` (Task 5, passo 1). Não são placeholders — são instruções para não destruir código que este plano não viu por inteiro.
