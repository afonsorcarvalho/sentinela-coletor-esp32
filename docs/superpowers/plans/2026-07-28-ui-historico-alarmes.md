# Historico de alarmes — plano de implementacao

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Uma tela de historico de alarmes no coletor, com uma linha por episodio (entrada, saida, duracao, reconhecimento), sobre um anel de 50 em RAM alimentado pela esteira de alarmes.

**Architecture:** A logica pura (anel, emparelhamento por borda, contagem, duracao) vive num modulo sem LVGL que corre nos testes de host; a tela e um `lv_table` no molde do `ui_diag.c`. A alimentacao entra por dentro do `ui_alarme_mostrar`/`ui_alarme_esconder`, que ja fazem deteccao de borda, para que a esteira e o historico nao possam discordar.

**Tech Stack:** ESP-IDF 5.x, LVGL 9.2, PlatformIO (`env:coletor` no alvo, `env:native` no host), Unity para os testes de host.

**Spec:** [docs/superpowers/specs/2026-07-28-ui-historico-alarmes-design.md](../specs/2026-07-28-ui-historico-alarmes-design.md)

---

## Estrutura de ficheiros

| Ficheiro | Responsabilidade |
|----------|------------------|
| `src/ui/ui_historico_dados.h` (novo) | API do anel de episodios. Sem LVGL |
| `src/ui/ui_historico_dados.c` (novo) | Anel, emparelhamento por borda, contagem total, formatacao da duracao. **Testado no host** |
| `test/test_ui_historico/test_ui_historico.c` (novo) | Testes Unity do modulo puro |
| `src/ui/ui_historico.c` (novo) | A tela: `lv_table`, titulo com contagem, sombra do scroll, estado vazio |
| `src/ui/ui_interno.h` | Declara `ui_historico_criar`, os getters do relogio |
| `src/ui/ui.h` | Declara `ui_historico_reconhecer`; assinatura nova de `ui_atualizar_status` |
| `src/ui/ui.c` | Guarda o relogio; regista o destino da gaveta |
| `src/ui/ui_alarmes.c` | Engancha abrir/fechar episodio nas duas funcoes de borda |
| `src/ui/ui_mock.c` | Semeia 60 episodios; passa o dia ao `ui_atualizar_status` |
| `platformio.ini` | Acrescenta o modulo puro ao `build_src_filter` do `env:native` |

---

### Task 1: Modulo puro — abrir e fechar episodios por borda

**Files:**
- Create: `src/ui/ui_historico_dados.h`
- Create: `src/ui/ui_historico_dados.c`
- Create: `test/test_ui_historico/test_ui_historico.c`
- Modify: `platformio.ini:30`

- [ ] **Step 1: Criar o cabecalho**

Ficheiro `src/ui/ui_historico_dados.h`:

```c
/*
 * Anel de episodios de alarme. Sem LVGL, sem estado de tela — so dados.
 * Isolado assim porque e onde vivem os erros de fronteira (anel a dar a volta,
 * episodio aberto que nunca fecha, reconhecer um sensor que nunca alarmou), e
 * esses testam-se no host.
 *
 * Um EPISODIO e um par entrada/saida. O arquivo do SD guarda uma linha por
 * TRANSICAO; a tela quer uma linha por episodio. A conversao e aqui.
 *
 * Sem trava propria: chamar sempre sob ui_lock().
 *
 * Os sensor_id sao comparados ja truncados em UI_HIST_ID - 1 caracteres. Nada
 * na UI usa ids tao longos (o ui_interno.h tambem os corta em 48), mas acima
 * disso dois sensores diferentes passam a ser o mesmo para este modulo.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

#define UI_HIST_ALARMES 50
#define UI_HIST_ID 48
#define UI_HIST_HORA 9 /* "14:03:07" + NUL */
#define UI_HIST_DIA 6  /* "28/07" + NUL */

typedef struct {
    char sensor_id[UI_HIST_ID];
    char limite[4];                      /* "MAX" / "MIN" / "?" */
    char dia_entrada[UI_HIST_DIA];
    char hora_entrada[UI_HIST_HORA];
    char hora_saida[UI_HIST_HORA];       /* "" enquanto em curso */
    char hora_reconhecido[UI_HIST_HORA]; /* "" se ninguem reconheceu */
    uint32_t entrada_ms, saida_ms;
} ui_episodio_t;

void ui_hist_limpar(void);

/* Abre um episodio. Idempotente por sensor: com um episodio ja aberto para
 * aquele sensor, nao faz nada. `violacao` e a string da esteira ("acima" /
 * "abaixo"); qualquer outra coisa grava "?" em vez de adivinhar. */
void ui_hist_abrir(const char *sensor_id, const char *violacao,
                   const char *dia, const char *hora, uint32_t agora_ms);

/* Fecha o episodio aberto do sensor. Sem episodio aberto, nao faz nada. */
void ui_hist_fechar(const char *sensor_id, const char *hora, uint32_t agora_ms);

/* Carimba o episodio aberto do sensor; sem nenhum aberto, o mais recente ja
 * fechado. Sensor sem episodio nenhum: nao faz nada. */
void ui_hist_reconhecer(const char *sensor_id, const char *hora);

size_t ui_hist_guardados(void);    /* <= UI_HIST_ALARMES */
unsigned long ui_hist_total(void); /* todos desde o arranque, nunca decresce */

/* i = 0 e o MAIS RECENTE. NULL se i >= ui_hist_guardados(). */
const ui_episodio_t *ui_hist_ver(size_t i);

/* "< 1 min" / "18 min" / "2 h 05". Em curso conta ate `agora_ms`. */
void ui_hist_duracao(const ui_episodio_t *e, uint32_t agora_ms, char *buf, size_t n);
```

- [ ] **Step 2: Escrever o teste que falha**

Ficheiro `test/test_ui_historico/test_ui_historico.c`:

```c
#include <string.h>
#include <unity.h>

#include "ui/ui_historico_dados.h"

void setUp(void) { ui_hist_limpar(); }
void tearDown(void) {}

void test_abrir_cria_episodio_em_curso(void) {
    ui_hist_abrir("CAM-01", "acima", "28/07", "14:03:07", 1000);

    TEST_ASSERT_EQUAL_UINT(1, ui_hist_guardados());
    TEST_ASSERT_EQUAL_UINT(1, ui_hist_total());

    const ui_episodio_t *e = ui_hist_ver(0);
    TEST_ASSERT_NOT_NULL(e);
    TEST_ASSERT_EQUAL_STRING("CAM-01", e->sensor_id);
    TEST_ASSERT_EQUAL_STRING("MAX", e->limite);
    TEST_ASSERT_EQUAL_STRING("28/07", e->dia_entrada);
    TEST_ASSERT_EQUAL_STRING("14:03:07", e->hora_entrada);
    /* Em curso: sem hora de saida. */
    TEST_ASSERT_EQUAL_STRING("", e->hora_saida);
}

/* A esteira chama mostrar a CADA SEGUNDO, nao so na transicao. Sem esta
 * guarda, um alarme de 20 minutos criava 1200 episodios. */
void test_abrir_repetido_nao_duplica(void) {
    ui_hist_abrir("CAM-01", "acima", "28/07", "14:03:07", 1000);
    ui_hist_abrir("CAM-01", "acima", "28/07", "14:03:08", 2000);
    ui_hist_abrir("CAM-01", "acima", "28/07", "14:03:09", 3000);

    TEST_ASSERT_EQUAL_UINT(1, ui_hist_guardados());
    TEST_ASSERT_EQUAL_UINT(1, ui_hist_total());
    /* A hora de entrada e a da PRIMEIRA, nao a da ultima. */
    TEST_ASSERT_EQUAL_STRING("14:03:07", ui_hist_ver(0)->hora_entrada);
}

void test_abaixo_vira_min(void) {
    ui_hist_abrir("CAM-03", "abaixo", "28/07", "09:12:00", 1000);
    TEST_ASSERT_EQUAL_STRING("MIN", ui_hist_ver(0)->limite);
}

/* Violacao desconhecida nao pode virar MAX por defeito: um alarme de minimo
 * mostrado como maximo manda o tecnico ao sitio errado. */
void test_violacao_desconhecida_fica_marcada(void) {
    ui_hist_abrir("CAM-04", "sei-la", "28/07", "09:12:00", 1000);
    TEST_ASSERT_EQUAL_STRING("?", ui_hist_ver(0)->limite);
}

void test_fechar_carimba_a_saida(void) {
    ui_hist_abrir("CAM-01", "acima", "28/07", "14:03:07", 1000);
    ui_hist_fechar("CAM-01", "14:21:30", 1081000);

    const ui_episodio_t *e = ui_hist_ver(0);
    TEST_ASSERT_EQUAL_STRING("14:21:30", e->hora_saida);
    TEST_ASSERT_EQUAL_UINT32(1081000, e->saida_ms);
    /* Nao criou episodio novo. */
    TEST_ASSERT_EQUAL_UINT(1, ui_hist_guardados());
}

/* A esteira tambem chama esconder a cada segundo quando NAO ha alarme. */
void test_fechar_sem_episodio_aberto_nao_faz_nada(void) {
    ui_hist_fechar("CAM-09", "14:21:30", 1081000);
    TEST_ASSERT_EQUAL_UINT(0, ui_hist_guardados());
    TEST_ASSERT_EQUAL_UINT(0, ui_hist_total());
}

void test_fechar_duas_vezes_nao_mexe_na_segunda(void) {
    ui_hist_abrir("CAM-01", "acima", "28/07", "14:03:07", 1000);
    ui_hist_fechar("CAM-01", "14:21:30", 1081000);
    ui_hist_fechar("CAM-01", "15:00:00", 4000000);

    TEST_ASSERT_EQUAL_STRING("14:21:30", ui_hist_ver(0)->hora_saida);
}

/* Fechado e reaberto e um episodio NOVO, nao a continuacao do anterior. */
void test_reabrir_depois_de_fechar_cria_novo(void) {
    ui_hist_abrir("CAM-01", "acima", "28/07", "14:03:07", 1000);
    ui_hist_fechar("CAM-01", "14:21:30", 1081000);
    ui_hist_abrir("CAM-01", "abaixo", "28/07", "16:00:00", 8000000);

    TEST_ASSERT_EQUAL_UINT(2, ui_hist_guardados());
    TEST_ASSERT_EQUAL_UINT(2, ui_hist_total());
    /* O mais recente vem primeiro. */
    TEST_ASSERT_EQUAL_STRING("16:00:00", ui_hist_ver(0)->hora_entrada);
    TEST_ASSERT_EQUAL_STRING("MIN", ui_hist_ver(0)->limite);
    TEST_ASSERT_EQUAL_STRING("14:03:07", ui_hist_ver(1)->hora_entrada);
}

/* Dois sensores em alarme ao mesmo tempo tem de ter episodios independentes. */
void test_dois_sensores_em_simultaneo(void) {
    ui_hist_abrir("CAM-01", "acima", "28/07", "14:03:07", 1000);
    ui_hist_abrir("AMB-02", "abaixo", "28/07", "14:05:00", 120000);
    ui_hist_fechar("CAM-01", "14:21:30", 1081000);

    TEST_ASSERT_EQUAL_UINT(2, ui_hist_guardados());
    /* O AMB-02 e o mais recente e continua em curso. */
    TEST_ASSERT_EQUAL_STRING("AMB-02", ui_hist_ver(0)->sensor_id);
    TEST_ASSERT_EQUAL_STRING("", ui_hist_ver(0)->hora_saida);
    TEST_ASSERT_EQUAL_STRING("CAM-01", ui_hist_ver(1)->sensor_id);
    TEST_ASSERT_EQUAL_STRING("14:21:30", ui_hist_ver(1)->hora_saida);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_abrir_cria_episodio_em_curso);
    RUN_TEST(test_abrir_repetido_nao_duplica);
    RUN_TEST(test_abaixo_vira_min);
    RUN_TEST(test_violacao_desconhecida_fica_marcada);
    RUN_TEST(test_fechar_carimba_a_saida);
    RUN_TEST(test_fechar_sem_episodio_aberto_nao_faz_nada);
    RUN_TEST(test_fechar_duas_vezes_nao_mexe_na_segunda);
    RUN_TEST(test_reabrir_depois_de_fechar_cria_novo);
    RUN_TEST(test_dois_sensores_em_simultaneo);
    return UNITY_END();
}
```

- [ ] **Step 3: Ligar o modulo ao build de host**

Em `platformio.ini`, na linha 30, trocar:

```ini
build_src_filter = +<ui/ui_calc.c>
```

por:

```ini
build_src_filter = +<ui/ui_calc.c> +<ui/ui_historico_dados.c>
```

- [ ] **Step 4: Correr o teste e confirmar que falha**

Run: `pio test -e native`
Expected: FALHA na compilacao — `ui/ui_historico_dados.h: No such file or directory` no primeiro passo, e depois erros de simbolo por resolver (`undefined reference to ui_hist_limpar`) assim que o cabecalho existir mas o `.c` nao.

- [ ] **Step 5: Implementar o modulo**

Ficheiro `src/ui/ui_historico_dados.c`:

```c
#include "ui/ui_historico_dados.h"

#include <stdio.h>
#include <string.h>

static ui_episodio_t anel[UI_HIST_ALARMES];
static size_t n_guardados;  /* <= UI_HIST_ALARMES */
static size_t proximo;      /* onde entra o proximo */
static unsigned long total; /* todos desde o arranque */

void ui_hist_limpar(void) {
    memset(anel, 0, sizeof anel);
    n_guardados = 0;
    proximo = 0;
    total = 0;
}

size_t ui_hist_guardados(void) { return n_guardados; }
unsigned long ui_hist_total(void) { return total; }

const ui_episodio_t *ui_hist_ver(size_t i) {
    if (i >= n_guardados) return NULL;
    /* proximo aponta para a proxima escrita, portanto proximo-1 e o mais
     * recente. Somar UI_HIST_ALARMES antes do modulo evita o underflow do
     * size_t, que daria um indice enorme em vez de dar a volta. Uma vez chega:
     * com proximo <= 49 e i <= 49, o minimo de proximo + 50 - 1 - i e zero. */
    size_t idx = (proximo + UI_HIST_ALARMES - 1 - i) % UI_HIST_ALARMES;
    return &anel[idx];
}

/* Devolve o episodio ABERTO daquele sensor, ou NULL.
 * So pode haver um: o ui_hist_abrir guarda-se contra o segundo. */
static ui_episodio_t *aberto_de(const char *sensor_id) {
    for (size_t i = 0; i < n_guardados; i++) {
        ui_episodio_t *e = (ui_episodio_t *)ui_hist_ver(i);
        if (e->hora_saida[0] == '\0' && strcmp(e->sensor_id, sensor_id) == 0) {
            return e;
        }
    }
    return NULL;
}

void ui_hist_abrir(const char *sensor_id, const char *violacao,
                   const char *dia, const char *hora, uint32_t agora_ms) {
    if (!sensor_id || !*sensor_id) return;
    /* A esteira chama isto a cada segundo enquanto o alarme durar. Sem esta
     * guarda, um alarme de 20 minutos enchia o anel sozinho. */
    if (aberto_de(sensor_id)) return;

    ui_episodio_t *e = &anel[proximo];
    memset(e, 0, sizeof *e);
    snprintf(e->sensor_id, sizeof e->sensor_id, "%s", sensor_id);
    /* Comparacao exacta: "acima" e "abaixo" comecam os dois por 'a', portanto
     * qualquer atalho pelo primeiro caractere trocava um pelo outro. E uma
     * violacao desconhecida fica "?" em vez de virar MAX por defeito — um
     * alarme de minimo mostrado como maximo manda o tecnico ao sitio errado. */
    if (violacao && strcmp(violacao, "acima") == 0) {
        snprintf(e->limite, sizeof e->limite, "MAX");
    } else if (violacao && strcmp(violacao, "abaixo") == 0) {
        snprintf(e->limite, sizeof e->limite, "MIN");
    } else {
        snprintf(e->limite, sizeof e->limite, "?");
    }
    snprintf(e->dia_entrada, sizeof e->dia_entrada, "%s", dia ? dia : "");
    snprintf(e->hora_entrada, sizeof e->hora_entrada, "%s", hora ? hora : "");
    e->entrada_ms = agora_ms;

    proximo = (proximo + 1) % UI_HIST_ALARMES;
    if (n_guardados < UI_HIST_ALARMES) n_guardados++;
    total++;
}

void ui_hist_fechar(const char *sensor_id, const char *hora, uint32_t agora_ms) {
    if (!sensor_id || !*sensor_id) return;
    ui_episodio_t *e = aberto_de(sensor_id);
    /* Sem episodio aberto nao ha nada a fechar. Acontece a cada segundo em que
     * o sensor esta bem, e depois de o anel dar a volta por cima de um episodio
     * que ficou aberto. Nos dois casos, calar-se e o correcto. */
    if (!e) return;
    /* Hora vazia NAO pode ir para o hora_saida: e o mesmo sentinela do "em
     * curso", e o episodio ficava zombie — lido como aberto apesar de ter
     * saida_ms, a bloquear todos os episodios seguintes daquele sensor pela
     * guarda de idempotencia, e com uma duracao a crescer para sempre.
     * "--:--:--" e o mesmo marcador que o ui_relogio_hora() devolve antes da
     * primeira sincronizacao. */
    snprintf(e->hora_saida, sizeof e->hora_saida, "%s",
             (hora && *hora) ? hora : "--:--:--");
    e->saida_ms = agora_ms;
}

void ui_hist_reconhecer(const char *sensor_id, const char *hora) {
    if (!sensor_id || !*sensor_id) return;
    ui_episodio_t *e = aberto_de(sensor_id);
    if (!e) {
        /* Sem nenhum aberto, carimba o mais recente ja fechado daquele sensor.
         * ui_hist_ver ja devolve do mais recente para o mais antigo. */
        for (size_t i = 0; i < n_guardados; i++) {
            ui_episodio_t *c = (ui_episodio_t *)ui_hist_ver(i);
            if (strcmp(c->sensor_id, sensor_id) == 0) { e = c; break; }
        }
    }
    if (!e) return;
    snprintf(e->hora_reconhecido, sizeof e->hora_reconhecido, "%s", hora ? hora : "");
}

void ui_hist_duracao(const ui_episodio_t *e, uint32_t agora_ms, char *buf, size_t n) {
    /* O buffer fica SEMPRE valido antes de qualquer saida em falso: quem chama
     * isto passa o resultado directo ao lv_table, e um buf por inicializar
     * seria desenhado como pilha crua ate ao primeiro NUL — rebentaria longe
     * daqui e sem deixar rasto no sitio do crash. */
    if (!buf || n == 0) return;
    buf[0] = '\0';
    if (!e) return;
    uint32_t fim = (e->hora_saida[0] == '\0') ? agora_ms : e->saida_ms;
    /* Subtraccao sem guard, de proposito. O uint32_t e definido modulo 2^32,
     * portanto atravessar a volta do millis() (49,7 dias) da o tempo
     * VERDADEIRO. Um "se fim < entrada entao zero" parece defensivo e e o
     * contrario: transforma a resposta certa em "< 1 min", e e a unica coisa
     * que ali pode acontecer, porque o ui_agora_ms e monotonico e o saida_ms so
     * e carimbado depois do entrada_ms. O ui_alarmes.c e o ui_detalhe.c ja
     * fazem assim. */
    uint32_t seg = (fim - e->entrada_ms) / 1000U;
    unsigned min = (unsigned)(seg / 60U);
    if (min < 1U) {
        snprintf(buf, n, "< 1 min");
    } else if (min < 60U) {
        snprintf(buf, n, "%u min", min);
    } else {
        snprintf(buf, n, "%u h %02u", min / 60U, min % 60U);
    }
}
```

- [ ] **Step 6: Correr o teste e confirmar que passa**

Run: `pio test -e native`
Expected: PASS nos 9 testes desta task, mais os que ja existiam em `test_ui_calc`.

- [ ] **Step 7: Commit**

```bash
git add src/ui/ui_historico_dados.h src/ui/ui_historico_dados.c test/test_ui_historico/test_ui_historico.c platformio.ini
git commit -m "feat(ui): episode ring for the alarm history, paired on the edge"
```

---

### Task 2: Modulo puro — reconhecimento

**Files:**
- Modify: `test/test_ui_historico/test_ui_historico.c`

O codigo de `ui_hist_reconhecer` ja foi escrito na Task 1. Esta task so lhe acrescenta a rede de testes, porque o comportamento tem tres ramos e nenhum deles esta coberto.

- [ ] **Step 1: Escrever os testes que falham**

Acrescentar a `test/test_ui_historico/test_ui_historico.c`, antes do `main`:

```c
void test_reconhecer_carimba_o_episodio_aberto(void) {
    ui_hist_abrir("CAM-01", "acima", "28/07", "14:03:07", 1000);
    ui_hist_reconhecer("CAM-01", "14:05:00");

    TEST_ASSERT_EQUAL_STRING("14:05:00", ui_hist_ver(0)->hora_reconhecido);
}

/* Reconhecer depois de o alarme sair e o caso normal: o tecnico chega tarde. */
void test_reconhecer_sem_aberto_apanha_o_ultimo_fechado(void) {
    ui_hist_abrir("CAM-01", "acima", "28/07", "10:00:00", 1000);
    ui_hist_fechar("CAM-01", "10:10:00", 601000);
    ui_hist_abrir("CAM-01", "acima", "28/07", "14:03:07", 20000000);
    ui_hist_fechar("CAM-01", "14:21:30", 21100000);

    ui_hist_reconhecer("CAM-01", "14:25:00");

    /* O mais recente, nao o primeiro. */
    TEST_ASSERT_EQUAL_STRING("14:25:00", ui_hist_ver(0)->hora_reconhecido);
    TEST_ASSERT_EQUAL_STRING("", ui_hist_ver(1)->hora_reconhecido);
}

void test_reconhecer_sensor_desconhecido_nao_faz_nada(void) {
    ui_hist_abrir("CAM-01", "acima", "28/07", "14:03:07", 1000);
    ui_hist_reconhecer("AMB-09", "14:05:00");

    TEST_ASSERT_EQUAL_STRING("", ui_hist_ver(0)->hora_reconhecido);
    TEST_ASSERT_EQUAL_UINT(1, ui_hist_guardados());
}

/*
 * Fechar sem hora nao pode deixar o episodio a ler como aberto: "" e o
 * sentinela do "em curso", e um zombie desses bloqueia o sensor para sempre —
 * a guarda de idempotencia ve-o como aberto e nunca mais deixa entrar um
 * episodio novo daquele sensor.
 *
 * O modulo ACEITA hora vazia e NULL (ha um ramo explicito para isso), portanto
 * tem de provar o que faz ao aceitar. Sem este teste, a garantia fica
 * pendurada numa promessa do ui_relogio_hora(), que so nasce na Task 5: se
 * alguma vez ele devolver NULL numa falha de RTC, nada na suite se queixa e o
 * zombie volta.
 *
 * Afirma o INVARIANTE, nao o literal: o dia em que alguem preferir "?" a
 * "--:--:--" o teste nao pode partir por causa disso.
 */
void test_fechar_com_hora_vazia_fecha_mesmo_assim(void) {
    ui_hist_abrir("CAM-01", "acima", "28/07", "14:03:07", 1000);
    ui_hist_fechar("CAM-01", "", 61000);
    TEST_ASSERT_NOT_EQUAL(0, ui_hist_ver(0)->hora_saida[0]);
    /* E o sensor tem de conseguir alarmar outra vez. */
    ui_hist_abrir("CAM-01", "acima", "28/07", "15:00:00", 4000000);
    TEST_ASSERT_EQUAL_UINT(2, ui_hist_guardados());
}

/* Com um aberto e um fechado do mesmo sensor, ganha o aberto — e o que esta a
 * acontecer agora, e e esse que o tecnico esta a ver na esteira. */
void test_reconhecer_prefere_o_aberto_ao_fechado(void) {
    ui_hist_abrir("CAM-01", "acima", "28/07", "10:00:00", 1000);
    ui_hist_fechar("CAM-01", "10:10:00", 601000);
    ui_hist_abrir("CAM-01", "acima", "28/07", "14:03:07", 20000000);

    ui_hist_reconhecer("CAM-01", "14:05:00");

    TEST_ASSERT_EQUAL_STRING("14:05:00", ui_hist_ver(0)->hora_reconhecido);
    TEST_ASSERT_EQUAL_STRING("", ui_hist_ver(1)->hora_reconhecido);
}
```

E registar no `main`, a seguir a `RUN_TEST(test_dois_sensores_em_simultaneo);`:

```c
    RUN_TEST(test_reconhecer_carimba_o_episodio_aberto);
    RUN_TEST(test_reconhecer_sem_aberto_apanha_o_ultimo_fechado);
    RUN_TEST(test_reconhecer_sensor_desconhecido_nao_faz_nada);
    RUN_TEST(test_reconhecer_prefere_o_aberto_ao_fechado);
    RUN_TEST(test_fechar_com_hora_vazia_fecha_mesmo_assim);
```

- [ ] **Step 2: Correr os testes**

Run: `pio test -e native`
Expected: PASS. Se `test_reconhecer_prefere_o_aberto_ao_fechado` falhar, a ordem dos ramos em `ui_hist_reconhecer` esta trocada — o `aberto_de` tem de ser tentado primeiro.

- [ ] **Step 3: Commit**

```bash
git add test/test_ui_historico/test_ui_historico.c
git commit -m "test(ui): cover the three branches of alarm acknowledgement"
```

---

### Task 3: Modulo puro — anel cheio e contagem total

**Files:**
- Modify: `test/test_ui_historico/test_ui_historico.c`

- [ ] **Step 1: Escrever os testes que falham**

Acrescentar antes do `main`:

```c
/* O anel guarda 50 e a contagem total conta todos. E essa diferenca que
 * permite ao rodape dizer "50 de 137" em vez de calar o que descartou. */
void test_anel_cheio_guarda_os_ultimos_e_conta_todos(void) {
    char id[UI_HIST_ID];
    for (unsigned i = 0; i < 60; i++) {
        snprintf(id, sizeof id, "S-%02u", i);
        ui_hist_abrir(id, "acima", "28/07", "10:00:00", 1000 * (i + 1));
        ui_hist_fechar(id, "10:01:00", 1000 * (i + 1) + 60000);
    }

    TEST_ASSERT_EQUAL_UINT(UI_HIST_ALARMES, ui_hist_guardados());
    TEST_ASSERT_EQUAL_UINT(60, ui_hist_total());

    /* O mais recente e o ultimo que entrou. */
    TEST_ASSERT_EQUAL_STRING("S-59", ui_hist_ver(0)->sensor_id);
    /* O mais antigo ainda guardado e o 60-50 = 10. */
    TEST_ASSERT_EQUAL_STRING("S-10", ui_hist_ver(UI_HIST_ALARMES - 1)->sensor_id);
    /* Nao ha um 51.o. */
    TEST_ASSERT_NULL(ui_hist_ver(UI_HIST_ALARMES));
}

void test_ver_fora_do_alcance_devolve_nulo(void) {
    TEST_ASSERT_NULL(ui_hist_ver(0));
    ui_hist_abrir("CAM-01", "acima", "28/07", "14:03:07", 1000);
    TEST_ASSERT_NOT_NULL(ui_hist_ver(0));
    TEST_ASSERT_NULL(ui_hist_ver(1));
}

void test_limpar_zera_tudo_incluindo_o_total(void) {
    ui_hist_abrir("CAM-01", "acima", "28/07", "14:03:07", 1000);
    ui_hist_limpar();

    TEST_ASSERT_EQUAL_UINT(0, ui_hist_guardados());
    TEST_ASSERT_EQUAL_UINT(0, ui_hist_total());
    TEST_ASSERT_NULL(ui_hist_ver(0));
}
```

Registar no `main`:

```c
    RUN_TEST(test_anel_cheio_guarda_os_ultimos_e_conta_todos);
    RUN_TEST(test_ver_fora_do_alcance_devolve_nulo);
    RUN_TEST(test_limpar_zera_tudo_incluindo_o_total);
```

Acrescentar `#include <stdio.h>` ao topo do ficheiro de testes, para o `snprintf`.

- [ ] **Step 2: Correr os testes**

Run: `pio test -e native`
Expected: PASS. Uma falha em `test_anel_cheio_...` com um indice absurdo aponta para o underflow do `size_t` em `ui_hist_ver` — e por isso que a formula soma `UI_HIST_ALARMES` antes do modulo. **Uma vez chega**, e nao duas: com `proximo <= 49` e `i <= 49`, o minimo de `proximo + 50 - 1 - i` e exactamente zero. Se este teste falhar, o erro esta noutro sitio — repor um `* 2` so esconde o sintoma.

- [ ] **Step 3: Commit**

```bash
git add test/test_ui_historico/test_ui_historico.c
git commit -m "test(ui): pin the ring wraparound and the total counter"
```

---

### Task 4: Modulo puro — formatacao da duracao

**Files:**
- Modify: `test/test_ui_historico/test_ui_historico.c`

- [ ] **Step 1: Escrever os testes que falham**

Acrescentar antes do `main`:

```c
void test_duracao_de_episodio_fechado(void) {
    char buf[16];
    ui_hist_abrir("CAM-01", "acima", "28/07", "14:03:00", 0);
    ui_hist_fechar("CAM-01", "14:21:00", 18U * 60U * 1000U);

    ui_hist_duracao(ui_hist_ver(0), 0, buf, sizeof buf);
    TEST_ASSERT_EQUAL_STRING("18 min", buf);
}

/* Em curso conta ate agora, nao ate um saida_ms que ainda nao existe. */
void test_duracao_em_curso_conta_ate_agora(void) {
    char buf[16];
    ui_hist_abrir("AMB-02", "acima", "28/07", "08:55:00", 1000);

    ui_hist_duracao(ui_hist_ver(0), 1000 + 12U * 60U * 1000U, buf, sizeof buf);
    TEST_ASSERT_EQUAL_STRING("12 min", buf);
}

/* Menos de um minuto nao pode ser "0 min": um alarme que existiu nao pode
 * mostrar-se como se nao tivesse durado nada. */
void test_duracao_abaixo_de_um_minuto(void) {
    char buf[16];
    ui_hist_abrir("CAM-01", "acima", "28/07", "14:03:00", 0);
    ui_hist_fechar("CAM-01", "14:03:30", 30000);

    ui_hist_duracao(ui_hist_ver(0), 0, buf, sizeof buf);
    TEST_ASSERT_EQUAL_STRING("< 1 min", buf);
}

void test_duracao_passa_a_horas(void) {
    char buf[16];
    ui_hist_abrir("CAM-01", "acima", "28/07", "10:00:00", 0);
    ui_hist_fechar("CAM-01", "12:05:00", 125U * 60U * 1000U);

    ui_hist_duracao(ui_hist_ver(0), 0, buf, sizeof buf);
    TEST_ASSERT_EQUAL_STRING("2 h 05", buf);
}

/* Episodio nulo tem de deixar o buffer VAZIO, nao intacto: quem chama passa o
 * resultado directo ao lv_table, e uma pilha por inicializar seria desenhada
 * como texto ate ao primeiro NUL. */
void test_duracao_de_nulo_esvazia_o_buffer(void) {
    char buf[16] = "lixo";
    ui_hist_duracao(NULL, 0, buf, sizeof buf);
    TEST_ASSERT_EQUAL_STRING("", buf);
}
```

**Nota:** o teste da volta do relogio (`test_duracao_atravessa_a_volta_do_relogio`)
ja entrou na Task 1, junto com a remocao do guard que o motivou. Nao repetir aqui.

Registar no `main`:

```c
    RUN_TEST(test_duracao_de_episodio_fechado);
    RUN_TEST(test_duracao_em_curso_conta_ate_agora);
    RUN_TEST(test_duracao_abaixo_de_um_minuto);
    RUN_TEST(test_duracao_passa_a_horas);
    RUN_TEST(test_duracao_de_nulo_esvazia_o_buffer);
```

- [ ] **Step 2: Correr os testes**

Run: `pio test -e native`
Expected: PASS nos 21 testes do `test_ui_historico`.

- [ ] **Step 3: Commit**

```bash
git add test/test_ui_historico/test_ui_historico.c
git commit -m "test(ui): pin the duration formatting, including the sub-minute case"
```

---

### Task 5: Relogio de parede na UI

A UI nao tem data nenhuma e a hora chega ja formatada, so para ser pintada. O historico precisa das duas para carimbar episodios.

**Files:**
- Modify: `src/ui/ui.h:23-24`
- Modify: `src/ui/ui.c` (funcao `ui_atualizar_status`)
- Modify: `src/ui/ui_interno.h`
- Modify: `src/ui/ui_mock.c` (a chamada a `ui_atualizar_status`)

- [ ] **Step 1: Mudar a assinatura publica**

Em `src/ui/ui.h`, trocar:

```c
void ui_atualizar_status(int wifi_ok, int mqtt_ok, unsigned long sd_livre_kb,
                         const char *hora);
```

por:

```c
/* `dia` no formato "DD/MM" e `hora` em "HH:MM:SS". A barra superior mostra so a
 * hora; o `dia` existe porque o historico de alarmes carimba episodios que
 * atravessam a meia-noite, e "14:03" sozinho nao distingue ontem de hoje. */
void ui_atualizar_status(int wifi_ok, int mqtt_ok, unsigned long sd_livre_kb,
                         const char *dia, const char *hora);
```

- [ ] **Step 2: Guardar o relogio no ui.c**

Em `src/ui/ui.c`, acrescentar acima de `ui_atualizar_status`:

```c
/* Ultimo relogio recebido. E a unica nocao de hora de parede que a UI tem: nao
 * ha RTC ligado nem NTP ate a T15. Quem carimba episodios le daqui. */
static char relogio_dia[UI_HIST_DIA] = "--/--";
static char relogio_hora[UI_HIST_HORA] = "--:--:--";

const char *ui_relogio_dia(void) { return relogio_dia; }
const char *ui_relogio_hora(void) { return relogio_hora; }
```

E acrescentar o include no topo do ficheiro, junto aos outros `#include "ui..."`:

```c
#include "ui_historico_dados.h"
```

Depois trocar o corpo de `ui_atualizar_status`:

```c
void ui_atualizar_status(int wifi_ok, int mqtt_ok, unsigned long sd_livre_kb,
                         const char *dia, const char *hora) {
    ui_lock();
    lv_label_set_text_fmt(rot_wifi, LV_SYMBOL_WIFI " %s", wifi_ok ? "OK" : "--");
    lv_obj_set_style_text_color(rot_wifi, lv_color_hex(wifi_ok ? COR_OK : COR_OFFLINE), 0);
    lv_label_set_text_fmt(rot_mqtt, LV_SYMBOL_UPLOAD " %s", mqtt_ok ? "OK" : "--");
    lv_obj_set_style_text_color(rot_mqtt, lv_color_hex(mqtt_ok ? COR_OK : COR_OFFLINE), 0);
    lv_label_set_text_fmt(rot_sd, LV_SYMBOL_SD_CARD " %lu MB", sd_livre_kb / 1024UL);
    lv_label_set_text(rot_hora, hora ? hora : "--:--:--");
    if (dia && *dia) snprintf(relogio_dia, sizeof relogio_dia, "%s", dia);
    if (hora && *hora) snprintf(relogio_hora, sizeof relogio_hora, "%s", hora);
    ui_unlock();
}
```

- [ ] **Step 3: Declarar os getters no cabecalho interno**

Em `src/ui/ui_interno.h`, junto a declaracao de `ui_agora_ms`:

```c
/* Hora de parede como a UI a conhece: o que o ultimo ui_atualizar_status trouxe.
 * Devolvem sempre uma string valida ("--/--" / "--:--:--" antes da primeira). */
const char *ui_relogio_dia(void);
const char *ui_relogio_hora(void);
```

- [ ] **Step 4: Actualizar o unico call site**

Em `src/ui/ui_mock.c`, trocar:

```c
        ui_atualizar_status(1, 1, 7 * 1024 * 1024, "14:32:07");
```

por:

```c
        ui_atualizar_status(1, 1, 7 * 1024 * 1024, "28/07", "14:32:07");
```

- [ ] **Step 5: Compilar**

Run: `pio run -e coletor`
Expected: SUCCESS. Um erro de "too few arguments to function 'ui_atualizar_status'" quer dizer que ficou outro call site por actualizar — procurar com `grep -rn ui_atualizar_status src/`.

- [ ] **Step 6: Commit**

```bash
git add src/ui/ui.h src/ui/ui.c src/ui/ui_interno.h src/ui/ui_mock.c
git commit -m "feat(ui): give the UI a wall clock with a date, not just a time string"
```

---

### Task 6: Enganchar o historico na esteira

**Files:**
- Modify: `src/ui/ui_alarmes.c` (funcoes `ui_alarme_mostrar` e `ui_alarme_esconder`)
- Modify: `src/ui/ui.h`

- [ ] **Step 1: Declarar a funcao publica de reconhecimento**

Em `src/ui/ui.h`, a seguir a `void ui_alarme_esconder(const char *sensor_id);`:

```c
/* Carimba a hora de reconhecimento no episodio do historico: o aberto daquele
 * sensor, ou o mais recente ja fechado. A tela de historico so MOSTRA o
 * reconhecimento — quem o regista e quem chama isto. */
void ui_historico_reconhecer(const char *sensor_id);
```

- [ ] **Step 2: Enganchar em `ui_alarme_mostrar`**

Em `src/ui/ui_alarmes.c`, acrescentar o include no topo, junto aos outros:

```c
#include "ui_historico_dados.h"
```

**Reestruturar a entrada de `ui_alarme_mostrar`.** O calculo do instante de
inicio sobe para fora do bloco de capacidade, e o historico abre no seu proprio
`if (!a)`:

```c
void ui_alarme_mostrar(const char *sensor_id, double valor,
                       const char *tipo_violacao, unsigned long segundos) {
    ui_lock();
    alarme_t *a = NULL;
    for (size_t i = 0; i < n_alarmes; i++) {
        if (strcmp(alarmes[i].sensor_id, sensor_id) == 0) { a = &alarmes[i]; break; }
    }

    /* `segundos` diz ha quanto tempo o alarme JA dura — depois de um reboot com
     * o alarme activo nao vem zero. A esteira ja o usa para o seu relogio; o
     * historico tem de partir do mesmo instante, senao o cartao diz "20 min" e a
     * linha do historico diz "< 1 min" para o mesmo alarme. Era exactamente a
     * discordancia que a decisao D4 do spec existe para impedir. */
    uint32_t desde_ms = ui_agora_ms() - (uint32_t)(segundos * 1000UL);

    /* O episodio abre-se AQUI e nao no chamador: este `if (!a)` e a borda de
     * subida. A esteira e o historico leem o mesmo sinal no mesmo instante,
     * portanto nao podem discordar.
     *
     * E fica FORA do teste de capacidade de proposito. A esteira so mostra 24
     * cartoes; o anel guarda 50. Com a esteira cheia, o bloco de baixo nao corre
     * e o 25.o alarme nunca chegaria ao historico — um furo silencioso, e logo
     * na altura em que ha mais alarmes do que alguem consegue ver. */
    if (!a) {
        ui_hist_abrir(sensor_id, tipo_violacao, ui_relogio_dia(),
                      ui_relogio_hora(), desde_ms);
    }
```

E dentro do bloco que ja existia, trocar a linha do `desde_ms` para reaproveitar
o valor calculado acima:

```c
        a->desde_ms = desde_ms;
```

- [ ] **Step 3: Enganchar em `ui_alarme_esconder`**

O fecho fica **fora** do laco que procura o cartao, logo a seguir ao `ui_lock()`:

```c
    /* Borda de descida, e fora do laco pela mesma razao que a subida ficou fora
     * do teste de capacidade: um alarme que a esteira nunca admitiu (a 25.a) nao
     * esta no vector, portanto o laco nunca o encontraria e o episodio NUNCA
     * fechava — duracao a crescer para sempre e, pior, a guarda de idempotencia
     * a bloquear todos os episodios futuros daquele sensor. Registar a entrada e
     * nunca registar a saida e pior do que nao registar nada.
     * O ui_hist_fechar nao faz nada sem episodio aberto, portanto chamar sempre
     * e seguro; custa uma varredura de <= 50 ids curtos. */
    ui_hist_fechar(sensor_id, ui_relogio_hora(), ui_agora_ms());
```

**Nota de honestidade:** hoje isto e inalcancavel — `UI_MAX_SENSORES` e
`UI_MAX_ALARMES` valem os dois 24, portanto a esteira cabe todos os sensores
registados. So passa a poder acontecer se as duas constantes divergirem, ou se
um id nao registado alarmar. Fica simetrico na mesma, porque e o tipo de
incoerencia que sobrevive ate alguem mexer nas constantes e depois falha em
silencio.

- [ ] **Step 4: Implementar `ui_historico_reconhecer`**

No fim de `src/ui/ui_alarmes.c`:

```c
void ui_historico_reconhecer(const char *sensor_id) {
    ui_lock();
    ui_hist_reconhecer(sensor_id, ui_relogio_hora());
    ui_unlock();
}
```

- [ ] **Step 5: Compilar**

Run: `pio run -e coletor`
Expected: SUCCESS.

- [ ] **Step 6: Commit**

```bash
git add src/ui/ui.h src/ui/ui_alarmes.c
git commit -m "feat(ui): open and close history episodes from the alarm strip's own edges"
```

---

### Task 7: A tela

**Files:**
- Create: `src/ui/ui_historico.c`
- Modify: `src/ui/ui_interno.h`

- [ ] **Step 1: Declarar a criacao**

Em `src/ui/ui_interno.h`, a seguir a `lv_obj_t *ui_config_criar(lv_obj_t *tela);`:

```c
/* Tela de historico de alarmes. Uma linha por episodio, mais recente em cima.
 * Mesmo contrato do ui_diag_criar. */
lv_obj_t *ui_historico_criar(lv_obj_t *tela);
```

- [ ] **Step 2: Escrever a tela**

Ficheiro `src/ui/ui_historico.c`:

```c
/*
 * Tela de historico de alarmes (spec 2026-07-28-ui-historico-alarmes-design.md).
 *
 * Responde a pergunta que a esteira nao responde: este sensor ja disparou
 * antes, quanto tempo esteve fora, e alguem deu por isso. A esteira e o
 * presente; isto e a memoria.
 *
 * So MOSTRA o reconhecimento. Reconhecer no painel arrasta a questao de quem
 * assina, que o design poe no tier regulado.
 */
#include <stdio.h>

#include "ui.h"
#include "ui_calc.h"
#include "ui_historico_dados.h"
#include "ui_interno.h"
#include "ui_tema.h"

#define COL_SENSOR 0
#define COL_LIMITE 1
#define COL_ENTRADA 2
#define COL_SAIDA 3
#define COL_DURACAO 4
#define COL_RECONH 5

#define TABELA_Y 50
#define TABELA_ALT 408

static lv_obj_t *tela_hist, *tabela_h, *rot_contagem, *sombra_h, *rot_vazio;

static void ao_tocar_voltar_h(lv_event_t *ev) {
    (void)ev;
    ui_voltar_ao_dashboard();
}

/* Mesma razao do ui_diag: a sombra diz que a lista continua, e apaga-se sozinha
 * ao fim porque o lv_obj_get_scroll_bottom ja desconta o scroll_y. */
static void atualizar_sombra_h(lv_event_t *ev) {
    (void)ev;
    if (!sombra_h || !tabela_h) return;
    lv_obj_update_layout(tabela_h);
    if (lv_obj_get_scroll_bottom(tabela_h) > 0) {
        lv_obj_remove_flag(sombra_h, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(sombra_h, LV_OBJ_FLAG_HIDDEN);
    }
}

/*
 * Reconstroi a tabela inteira. E barato (50 linhas de texto) e evita estado
 * incremental que se desalinha — a mesma escolha do dashboard.
 *
 * So corre com a tela visivel: um historico escondido nao precisa de ser
 * redesenhado, e os episodios em curso mudam de duracao a cada segundo.
 */
static void encher(void) {
    size_t n = ui_hist_guardados();
    unsigned long total = ui_hist_total();

    if (total > (unsigned long)n) {
        /* O anel encheu. Dizer quantos ficaram de fora e a diferenca entre uma
         * tela honesta e uma que mente por omissao. */
        lv_label_set_text_fmt(rot_contagem, "%u de %lu", (unsigned)n, total);
    } else {
        lv_label_set_text_fmt(rot_contagem, "%u", (unsigned)n);
    }

    if (n == 0) {
        lv_obj_add_flag(tabela_h, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(sombra_h, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(rot_vazio, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    lv_obj_remove_flag(tabela_h, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(rot_vazio, LV_OBJ_FLAG_HIDDEN);

    lv_table_set_row_count(tabela_h, (uint32_t)n + 1);
    uint32_t agora = ui_agora_ms();

    for (size_t i = 0; i < n; i++) {
        const ui_episodio_t *e = ui_hist_ver(i);
        uint32_t r = (uint32_t)i + 1;

        lv_table_set_cell_value(tabela_h, r, COL_SENSOR, e->sensor_id);
        lv_table_set_cell_value(tabela_h, r, COL_LIMITE, e->limite);
        /* A data vai SEMPRE na entrada. O lv_table nao faz linhas que
         * atravessem colunas, portanto separadores de dia estao fora; e sem
         * data um episodio de ontem as 14:03 le-se igual a um de hoje. */
        lv_table_set_cell_value_fmt(tabela_h, r, COL_ENTRADA, "%s %.5s",
                                    e->dia_entrada, e->hora_entrada);
        lv_table_set_cell_value(tabela_h, r, COL_SAIDA,
                                e->hora_saida[0] ? e->hora_saida : "em curso");

        char dur[16];
        ui_hist_duracao(e, agora, dur, sizeof dur);
        lv_table_set_cell_value(tabela_h, r, COL_DURACAO, dur);

        lv_table_set_cell_value(tabela_h, r, COL_RECONH,
                                e->hora_reconhecido[0] ? e->hora_reconhecido : "--");
    }
    atualizar_sombra_h(NULL);
}

/* Um segundo: e o passo da duracao dos episodios em curso. Com a tela
 * escondida nao ha nada a mostrar, e reconstruir 50 linhas por nada roubava
 * banda de PSRAM ao painel. */
static void ao_bater(lv_timer_t *t) {
    (void)t;
    if (!tela_hist || lv_obj_has_flag(tela_hist, LV_OBJ_FLAG_HIDDEN)) return;
    encher();
}

lv_obj_t *ui_historico_criar(lv_obj_t *pai) {
    tela_hist = lv_obj_create(pai);
    lv_obj_set_size(tela_hist, UI_LARGURA_PAINEL, 480);
    lv_obj_align(tela_hist, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_obj_set_style_bg_color(tela_hist, lv_color_hex(COR_FUNDO), 0);
    lv_obj_set_style_bg_opa(tela_hist, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(tela_hist, 0, 0);
    lv_obj_set_style_radius(tela_hist, 0, 0);
    lv_obj_set_style_pad_all(tela_hist, 0, 0);
    lv_obj_clear_flag(tela_hist, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(tela_hist, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t *voltar = lv_obj_create(tela_hist);
    lv_obj_set_size(voltar, 120, 34);
    lv_obj_align(voltar, LV_ALIGN_TOP_LEFT, 12, 6);
    ui_estilo_cartao(voltar);
    lv_obj_add_flag(voltar, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(voltar, ao_tocar_voltar_h, LV_EVENT_CLICKED, NULL);
    lv_obj_t *rv = ui_rotulo(voltar, LV_SYMBOL_LEFT " Voltar",
                             &lv_font_montserrat_16, COR_TEXTO);
    lv_obj_center(rv);

    lv_obj_t *tit = ui_rotulo(tela_hist, "ALARMES", &lv_font_montserrat_20,
                              COR_TEXTO_FRACO);
    lv_obj_align(tit, LV_ALIGN_TOP_LEFT, 148, 12);

    rot_contagem = ui_rotulo(tela_hist, "0", &lv_font_montserrat_20,
                             COR_TEXTO_FRACO);
    lv_obj_align(rot_contagem, LV_ALIGN_TOP_RIGHT, -12, 12);

    tabela_h = lv_table_create(tela_hist);
    lv_obj_set_size(tabela_h, 776, TABELA_ALT);
    lv_obj_align(tabela_h, LV_ALIGN_TOP_LEFT, 12, TABELA_Y);
    lv_obj_set_style_bg_color(tabela_h, lv_color_hex(COR_FUNDO), 0);
    lv_obj_set_style_border_color(tabela_h, lv_color_hex(COR_BORDA), 0);
    lv_obj_set_style_text_color(tabela_h, lv_color_hex(COR_TEXTO), LV_PART_ITEMS);
    lv_obj_set_style_text_font(tabela_h, &lv_font_montserrat_20, LV_PART_ITEMS);
    lv_obj_set_style_bg_color(tabela_h, lv_color_hex(COR_SUPERFICIE), LV_PART_ITEMS);
    lv_obj_set_style_border_color(tabela_h, lv_color_hex(COR_BORDA), LV_PART_ITEMS);
    lv_obj_set_style_pad_ver(tabela_h, 6, LV_PART_ITEMS);

    lv_table_set_column_count(tabela_h, 6);
    lv_table_set_row_count(tabela_h, 1);
    /* 205 + 75 + 130 + 105 + 105 + 130 = 750 de 776. A largura da coluna do
     * reconhecimento e mandada pelo CABECALHO (11 caracteres), nao pelo
     * conteudo (5). */
    lv_table_set_column_width(tabela_h, COL_SENSOR, 205);
    lv_table_set_column_width(tabela_h, COL_LIMITE, 75);
    lv_table_set_column_width(tabela_h, COL_ENTRADA, 130);
    lv_table_set_column_width(tabela_h, COL_SAIDA, 105);
    lv_table_set_column_width(tabela_h, COL_DURACAO, 105);
    lv_table_set_column_width(tabela_h, COL_RECONH, 130);
    lv_table_set_cell_value(tabela_h, 0, COL_SENSOR, "Sensor");
    lv_table_set_cell_value(tabela_h, 0, COL_LIMITE, "Limite");
    lv_table_set_cell_value(tabela_h, 0, COL_ENTRADA, "Entrada");
    lv_table_set_cell_value(tabela_h, 0, COL_SAIDA, "Saida");
    lv_table_set_cell_value(tabela_h, 0, COL_DURACAO, "Duracao");
    lv_table_set_cell_value(tabela_h, 0, COL_RECONH, "Reconhecido");

    lv_obj_add_event_cb(tabela_h, atualizar_sombra_h, LV_EVENT_SCROLL, NULL);

    sombra_h = lv_obj_create(tela_hist);
    lv_obj_set_size(sombra_h, 774, 28);
    lv_obj_align_to(sombra_h, tabela_h, LV_ALIGN_OUT_BOTTOM_MID, 0, -29);
    lv_obj_remove_flag(sombra_h, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(sombra_h, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_border_width(sombra_h, 0, 0);
    lv_obj_set_style_radius(sombra_h, 0, 0);
    lv_obj_set_style_pad_all(sombra_h, 0, 0);
    lv_obj_set_style_bg_color(sombra_h, lv_color_hex(COR_FUNDO), 0);
    lv_obj_set_style_bg_grad_color(sombra_h, lv_color_hex(COR_FUNDO), 0);
    lv_obj_set_style_bg_grad_dir(sombra_h, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_main_opa(sombra_h, LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_grad_opa(sombra_h, LV_OPA_COVER, 0);
    lv_obj_add_flag(sombra_h, LV_OBJ_FLAG_HIDDEN);

    /* "desde o arranque" de proposito: e a verdade enquanto o arquivo do SD nao
     * existir (T8), e separa "nunca houve" de "nao me lembro". */
    rot_vazio = ui_rotulo(tela_hist, "sem alarmes desde o arranque",
                          &lv_font_montserrat_20, COR_TEXTO_FRACO);
    lv_obj_align(rot_vazio, LV_ALIGN_CENTER, 0, 0);

    lv_timer_create(ao_bater, 1000, NULL);
    encher();
    return tela_hist;
}
```

- [ ] **Step 3: Truncar o sensor_id longo**

`lv_table` corta o texto que nao cabe sem aviso. Para o id ficar com reticencias
como nos tiles, acrescentar em `encher()`, no lugar da linha
`lv_table_set_cell_value(tabela_h, r, COL_SENSOR, e->sensor_id);`:

```c
        /* 205 px a montserrat_20 dao ~18 caracteres. Cortar em 18 com
         * reticencias e melhor do que deixar o lv_table cortar a meio de um
         * caractere sem dizer nada. */
        char id[24];
        if (strlen(e->sensor_id) > 18) {
            snprintf(id, sizeof id, "%.15s...", e->sensor_id);
        } else {
            snprintf(id, sizeof id, "%s", e->sensor_id);
        }
        lv_table_set_cell_value(tabela_h, r, COL_SENSOR, id);
```

E acrescentar `#include <string.h>` ao topo do ficheiro.

- [ ] **Step 4: Compilar**

Run: `pio run -e coletor`
Expected: SUCCESS.

- [ ] **Step 5: Commit**

```bash
git add src/ui/ui_historico.c src/ui/ui_interno.h
git commit -m "feat(ui): alarm history screen, one row per episode"
```

---

### Task 8: Ligar a gaveta

**Files:**
- Modify: `src/ui/ui.c:448`

- [ ] **Step 1: Trocar o destino**

Em `src/ui/ui.c`, trocar:

```c
    ui_gaveta_registrar_destino("Historico", "futuro", NULL, 1);
```

por:

```c
    /* O item "Historico" estava registado como futuro exactamente a espera
     * disto. Passa a "Alarmes", que e o nome que o Afonso escolheu e o que a
     * tela de facto mostra. */
    ui_gaveta_registrar_destino("Alarmes", "", ui_historico_criar(tela), 0);
```

- [ ] **Step 2: Compilar e gravar**

Run: `pio run -e coletor -t upload --upload-port COM9`
Expected: SUCCESS, e `Hash of data verified.`

- [ ] **Step 3: Confirmar no vidro**

```bash
python tools/tap.py COM9 RESET
python tools/tap.py COM9 TAP 8 300
python tools/snap.py COM9 docs/capturas/gaveta-com-alarmes.png
```

Expected: a gaveta abre e o terceiro item le-se `Alarmes`, aceso (nao cinzento
como o `Sobre`).

- [ ] **Step 4: Commit**

```bash
git add src/ui/ui.c docs/capturas/gaveta-com-alarmes.png
git commit -m "feat(ui): wire the Alarmes entry in the drawer to the history screen"
```

---

### Task 9: Mock com 60 episodios

**Files:**
- Modify: `src/ui/ui_mock.c`

- [ ] **Step 1: Semear o historico no arranque**

Em `src/ui/ui_mock.c`, acrescentar o include no topo:

```c
#include "ui_historico_dados.h"
```

E acrescentar esta funcao acima da tarefa do mock:

```c
/*
 * Sessenta episodios, nao doze. O anel guarda 50, portanto so com 60 e que o
 * transbordo e a contagem "50 de 60" ficam exercitados desde o primeiro
 * segundo. Em 2026-07-28 apareceram quatro mocks seguidos que nunca chegavam ao
 * caso dificil — tabela do diagnostico com 3 enderecos, ids todos com 6
 * caracteres, nenhum sensor offline — e todos obrigaram a edicoes a mao para se
 * ver o defeito. Um fixture que nao chega ao caso dificil nao prova nada.
 *
 * TODOS os episodios semeados ficam FECHADOS, e isso e deliberado. Deixar um
 * aberto nao funcionaria: o ciclo do mock chama ui_alarme_esconder para cada
 * sensor que nao esta em alarme, a cada segundo, e isso fecharia o episodio
 * semeado no primeiro segundo — a coluna mostraria "em curso" durante menos de
 * um quadro. Os episodios em curso vem dos alarmes VIVOS dos sensores, que
 * entram e saem sozinhos pelo caminho normal, e e assim que devem vir.
 */
static void semear_historico(void) {
    static const char *IDS[] = {"CAM-01", "CAM-02", "CAM-03", "AMB-01",
                                "AMB-02", "EST-01", "CAM-EXPEDICAO-06"};
    const size_t n_ids = sizeof IDS / sizeof IDS[0];

    for (unsigned i = 0; i < 60; i++) {
        const char *id = IDS[i % n_ids];
        /* Metade em 27/07, metade em 28/07: a coluna da entrada tem de mostrar
         * a data, e sem dois dias isso nao se ve. */
        const char *dia = (i < 30) ? "27/07" : "28/07";
        unsigned h = 6 + (i % 16);
        unsigned m = (i * 7) % 60;

        char hora_e[UI_HIST_HORA], hora_s[UI_HIST_HORA], hora_r[UI_HIST_HORA];
        snprintf(hora_e, sizeof hora_e, "%02u:%02u:00", h, m);
        snprintf(hora_s, sizeof hora_s, "%02u:%02u:00", h, (m + 18) % 60);
        snprintf(hora_r, sizeof hora_r, "%02u:%02u:00", h, (m + 22) % 60);

        uint32_t entrada_ms = 1000U * (i + 1U);
        ui_hist_abrir(id, (i % 2) ? "acima" : "abaixo", dia, hora_e, entrada_ms);
        ui_hist_fechar(id, hora_s, entrada_ms + (18U * 60U * 1000U));
        /* Um em cada tres reconhecido, para a coluna ter os dois estados. */
        if (i % 3 == 0) ui_hist_reconhecer(id, hora_r);
    }
    (void)n_ids;
}
```

- [ ] **Step 2: Chamar a semeadura**

Em `src/ui/ui_mock.c`, dentro da tarefa do mock, imediatamente antes do
`unsigned t = 0;`:

```c
    semear_historico();
```

- [ ] **Step 3: Compilar e gravar**

Run: `pio run -e coletor -t upload --upload-port COM9`
Expected: SUCCESS.

- [ ] **Step 4: Commit**

```bash
git add src/ui/ui_mock.c
git commit -m "test(ui): seed 60 history episodes so the ring actually overflows"
```

---

### Task 10: Verificacao no hardware

**Files:**
- Create: `docs/capturas/historico-*.png`

Cada passo e uma captura com toque injectado. A tela abre-se pela gaveta: item
`Alarmes`, terceiro da lista, centro em `(138, 152)` — a lista comeca em
`y = 42` e cada item tem 44 px com 8 px de intervalo, portanto o terceiro
centra-se em `42 + 2*(44+8) + 22 = 168`; usar `(138, 168)`.

- [ ] **Step 1: Tela cheia, com a sombra do scroll**

```bash
python tools/tap.py COM9 RESET
python tools/tap.py COM9 TAP 8 300
python tools/tap.py COM9 TAP 138 168
python tools/snap.py COM9 docs/capturas/historico-cheio.png
```

Expected: titulo `ALARMES`, contagem `50 de 60` no canto superior direito, seis
colunas, mais recente em cima, e a ultima linha visivel a desvanecer.

- [ ] **Step 2: Fim da lista, sem sombra**

```bash
python tools/tap.py COM9 DRAG 400 400 400 60 800
python tools/tap.py COM9 DRAG 400 400 400 60 800
python tools/tap.py COM9 DRAG 400 400 400 60 800
python tools/snap.py COM9 docs/capturas/historico-fim-da-lista.png
```

Expected: a ultima linha nitida e sem sombra por cima.

- [ ] **Step 3: Duracao a crescer num episodio em curso**

```bash
python tools/tap.py COM9 DRAG 400 100 400 440 800
python tools/snap.py COM9 /tmp/hist-a.png
sleep 65
python tools/snap.py COM9 /tmp/hist-b.png
```

Expected: nas linhas com `em curso`, a duracao em `/tmp/hist-b.png` esta pelo
menos um minuto acima da de `/tmp/hist-a.png`. Se nao mudar, o timer de 1 s nao
esta a correr ou o `encher()` esta a sair cedo pela verificacao de visibilidade.

**Os episodios em curso vem dos alarmes vivos, nao da semeadura** (ver a Task 9),
portanto pode nao haver nenhum no instante da captura: os sensores do mock entram
e saem de alarme em ciclos de ~42 s. Se a primeira captura nao mostrar nenhuma
linha `em curso` no topo, repetir o passo. O `AMB-03` e o `CAM-EXPEDICAO-06` sao
os que alarmam mais vezes.

- [ ] **Step 4: Id longo**

Confirmar em `docs/capturas/historico-cheio.png` que `CAM-EXPEDICAO-06` (16
caracteres) aparece **inteiro**, sem reticencias — a coluna tem 205 px, e o
corte so entra acima de 18 caracteres.

- [ ] **Step 5: Estado vazio**

Comentar temporariamente a chamada `semear_historico();` da Task 9 Step 2,
compilar, gravar e capturar:

```bash
pio run -e coletor -t upload --upload-port COM9
python tools/tap.py COM9 RESET
python tools/tap.py COM9 TAP 8 300
python tools/tap.py COM9 TAP 138 168
python tools/snap.py COM9 docs/capturas/historico-vazio.png
```

Expected: `sem alarmes desde o arranque` ao centro, sem tabela e sem sombra, e a
contagem a `0`. **Descomentar a chamada, recompilar e regravar antes do commit.**

- [ ] **Step 6: Commit**

```bash
git add docs/capturas/historico-cheio.png docs/capturas/historico-fim-da-lista.png docs/capturas/historico-vazio.png
git commit -m "docs: hardware captures of the alarm history screen"
```

---

### Task 11: Fechar a documentacao

**Files:**
- Modify: `TODO.md`
- Modify: `docs/UI.md`

- [ ] **Step 1: Registar no TODO**

Em `TODO.md`, na seccao `## Feito`, no topo:

```markdown
- 2026-07-28 — **Historico de alarmes**
  ([spec](docs/superpowers/specs/2026-07-28-ui-historico-alarmes-design.md),
  [plano](docs/superpowers/plans/2026-07-28-ui-historico-alarmes.md)).
  Anel de 50 episodios em RAM (`ui_historico_dados.c`, 21 testes de host) e a
  tela (`ui_historico.c`), no item `Alarmes` da gaveta — que era o `Historico`
  registado como futuro. Uma linha por episodio: sensor, limite MAX/MIN,
  entrada com data, saida ou "em curso", duracao e reconhecimento.
  Alimentado por dentro do `ui_alarme_mostrar`/`ui_alarme_esconder`, que ja
  faziam a deteccao de borda — a esteira e o historico leem o mesmo sinal no
  mesmo instante e nao podem discordar.
  `ui_atualizar_status` ganhou um parametro `dia`: a UI nao tinha data nenhuma,
  e sem ela "14:03" nao distingue ontem de hoje.
  **Pendente:** ler o arquivo do SD (T8) e a janela deslizante com carregamento
  por scroll. O rodape com contagem ja nasce a preparar-lhes o sitio.
```

- [ ] **Step 2: Registar no UI.md**

Em `docs/UI.md`, na linha que hoje diz que o historico esta fora de escopo,
trocar `historico` por uma nota de que passou a existir, mantendo `modal do
alarme`, `reconhecimento` e `tela "Sobre"` fora de escopo.

- [ ] **Step 3: Commit**

```bash
git add TODO.md docs/UI.md
git commit -m "docs: record the alarm history screen as done"
```

---

## Auto-revisao do plano

**Cobertura do spec:**

| Requisito do spec | Task |
|---|---|
| D1 anel de 50 + SD depois | 1, 3 |
| D2 so mostra o reconhecimento | 2, 7 |
| D3 uma linha por episodio | 1 |
| D4 alimentado por dentro da esteira | 6 |
| D5 MAX/MIN | 1 |
| D6 contagem `50 de 137` | 3, 7 |
| D7 item da gaveta | 8 |
| §3 relogio | 5 |
| §4 modelo de dados | 1 |
| §5 tela, colunas, sombra, estado vazio | 7 |
| §6 mock com 60 | 9 |
| §7 verificacao | 10 |

**Consistencia de nomes:** `ui_hist_*` para o modulo puro, `ui_historico_*` para
a tela e para a API publica. `ui_historico_reconhecer` (publica, pega o mutex)
chama `ui_hist_reconhecer` (pura). Os nomes das colunas `COL_*` do
`ui_historico.c` nao colidem com os do `ui_diag.c` por serem `static` a ficheiro.

**Risco conhecido:** `test/test_ui_historico/` nao entra no `test_ignore` do
`env:coletor`, tal como `test_ui_calc` tambem nao. Se `pio test -e coletor`
falhar a ligar por causa disto, acrescentar `test_ui_historico` ao
`test_ignore` do `env:coletor` — o modulo e puro e o seu sitio de teste e o
host.
