# UI do Coletor — Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Dashboard de sensores com densidade configurável e paginação automática, coluna de alarmes com esteira, e gaveta lateral de navegação, num painel de 800×480.

**Architecture:** A geometria (quantas páginas, que grade, que largura) é **lógica pura em C**, testada no host sem LVGL — é onde vivem os erros de fronteira. As telas consomem essas funções e não recalculam nada. Os dados entram por `ui_atualizar_leitura`, com a forma exata do `leitura_t` da Task 9 do plano do firmware, alimentados por um gerador de teste que a Task 9 depois substitui sem tocar nas telas.

**Tech Stack:** ESP-IDF 5.4.2 via pioarduino, LVGL 9.2 como componente gerido, Unity para testes de host (`env:native`).

**Spec:** `docs/superpowers/specs/2026-07-28-ui-coletor-dashboard-design.md` — leia antes de começar. Este plano implementa aquele documento e não repete os porquês.

---

## Estado inicial — leia antes da Task 1

**A árvore não compila.** Há trabalho não commitado, escrito antes do brainstorm, que contradiz o spec aprovado:

| Ficheiro | Estado | Destino |
|---|---|---|
| `src/ui/ui.c` | modificado, **não compila** — chama `ui_diag_criar`, `ui_provisionamento_criar`, `ui_detalhe_criar`, `ui_alarme_criar`, que não existem. O shell tem `tileview` horizontal de 3 telas e 3 pontos de tela no rodapé | Task 2 reescreve o shell |
| `src/ui/ui.h` | modificado, API pública nova | Task 2 finaliza |
| `src/ui/ui_interno.h` | novo | Task 2 finaliza |
| `src/ui/ui_tema.h` | novo, cores conforme o spec | **manter como está** |
| `src/ui/ui_dashboard.c` | novo, grade fixa sem densidade nem paginação | Task 3 reescreve |
| `lv_conf.h` | modificado: fontes 16/20/28/48, `LV_USE_QRCODE`, pool 96 KB | Task 2 acrescenta a fonte 40 |

O último commit que compila e corre é `a99c0f8`. Se precisar de comparar com algo que funciona, é esse.

---

## Constraints globais

- **Build só pelo PowerShell.** `pio run` lançado do Git Bash falha em silêncio — `MSYSTEM` faz o `idf_tools.py` recusar-se a correr e a plataforma engole o erro. Ver `docs/BUILD.md`.
  ```powershell
  & "$env:USERPROFILE\.platformio\penv\Scripts\pio.exe" run -e coletor -t upload
  ```
- `pio test -e native` pode correr no Git Bash — não usa a toolchain do IDF.
- Placa em **COM9**, console por USB Serial/JTAG. Para ler a série sem processo pendurado:
  ```powershell
  $port = New-Object System.IO.Ports.SerialPort 'COM9',115200,'None',8,'One'
  try { $port.Open(); Start-Sleep -Seconds 8; $port.ReadExisting() } finally { if ($port.IsOpen) { $port.Close() } }
  ```
- **Log de console não é prova de tela.** Toda task com resultado visual termina com o Afonso a olhar para o painel. Peça-lhe.
- Identificadores e comentários **em português**; mensagens de commit **em inglês**.
- Uma tarefa só mexe no LVGL. Toda a API pública pega `ui_lock()`/`ui_unlock()`.
- Cada task termina em commit. Nunca `--no-verify`.

---

## Estrutura de ficheiros

```
src/ui/
  ui.h              API pública (ui_iniciar, ui_registrar_sensor, ui_atualizar_*, ...)
  ui_interno.h      partilhado entre os ui_*.c: mutex, registo de sensores, protótipos
  ui_tema.h         cores, alturas, helpers de estilo            [existe, manter]
  ui_calc.c|.h      geometria pura: páginas, grade, largura      [Task 1 — testado no host]
  ui.c              painel/touch/LVGL + shell + API pública      [Task 2]
  ui_dashboard.c    grade, densidade, paginação, carrossel       [Tasks 3 e 4]
  ui_alarmes.c      coluna condicional + esteira                 [Task 5]
  ui_gaveta.c       gaveta lateral e puxador                     [Task 6]
  ui_diag.c         tela de diagnóstico                          [Task 7]
  ui_config.c       provisionamento com PIN e QR                 [Task 8]
  ui_detalhe.c      gráfico do sensor                            [Task 9]
  ui_mock.c         gerador de leituras falsas                   [Task 3]
test/
  test_ui_calc/     testes de host da geometria                  [Task 1]
```

---

### Task 1: Geometria pura, testada no host

Independente da UI partida. Corre em `env:native` e não toca em LVGL.

**Files:**
- Create: `src/ui/ui_calc.c`, `src/ui/ui_calc.h`
- Test: `test/test_ui_calc/test_ui_calc.c`

**Interfaces:**
- Consumes: nada.
- Produces:
  - `int ui_calc_densidade_valida(int densidade);` — devolve a densidade se for 1, 4, 6 ou 12; senão devolve 4.
  - `size_t ui_calc_paginas(size_t n_sensores, int densidade);` — **nunca devolve 0**: com zero sensores devolve 1, para haver página onde escrever que não há sensores.
  - `size_t ui_calc_pagina_do_indice(size_t indice, int densidade);`
  - `void ui_calc_grade(int densidade, int *colunas, int *linhas);`
  - `int ui_calc_largura_grade(int tem_alarme);` — 784 sem coluna de alarmes, 624 com.

- [ ] **Step 1: Escrever o teste falho**

`test/test_ui_calc/test_ui_calc.c`:

```c
#include <unity.h>
#include "ui/ui_calc.h"

void setUp(void) {}
void tearDown(void) {}

void test_densidade_invalida_cai_no_default(void) {
    TEST_ASSERT_EQUAL_INT(1, ui_calc_densidade_valida(1));
    TEST_ASSERT_EQUAL_INT(4, ui_calc_densidade_valida(4));
    TEST_ASSERT_EQUAL_INT(6, ui_calc_densidade_valida(6));
    TEST_ASSERT_EQUAL_INT(12, ui_calc_densidade_valida(12));
    /* Config errada nao pode deixar o painel sem tela. */
    TEST_ASSERT_EQUAL_INT(4, ui_calc_densidade_valida(0));
    TEST_ASSERT_EQUAL_INT(4, ui_calc_densidade_valida(5));
    TEST_ASSERT_EQUAL_INT(4, ui_calc_densidade_valida(-3));
    TEST_ASSERT_EQUAL_INT(4, ui_calc_densidade_valida(999));
}

void test_paginas_do_caso_tipico(void) {
    TEST_ASSERT_EQUAL_UINT(3, ui_calc_paginas(12, 4));
    TEST_ASSERT_EQUAL_UINT(2, ui_calc_paginas(12, 6));
    TEST_ASSERT_EQUAL_UINT(1, ui_calc_paginas(12, 12));
    TEST_ASSERT_EQUAL_UINT(12, ui_calc_paginas(12, 1));
}

void test_ultima_pagina_incompleta(void) {
    TEST_ASSERT_EQUAL_UINT(4, ui_calc_paginas(13, 4));  /* 3 cheias + 1 com um so */
    TEST_ASSERT_EQUAL_UINT(1, ui_calc_paginas(1, 4));
    TEST_ASSERT_EQUAL_UINT(2, ui_calc_paginas(7, 6));
}

/* Sem sensores a tela ficaria sem pagina nenhuma e o carrossel dividiria por
 * zero. Uma pagina vazia e onde se escreve "sem sensores na configuracao". */
void test_sem_sensores_ainda_ha_uma_pagina(void) {
    TEST_ASSERT_EQUAL_UINT(1, ui_calc_paginas(0, 4));
    TEST_ASSERT_EQUAL_UINT(1, ui_calc_paginas(0, 12));
}

void test_pagina_do_indice(void) {
    TEST_ASSERT_EQUAL_UINT(0, ui_calc_pagina_do_indice(0, 4));
    TEST_ASSERT_EQUAL_UINT(0, ui_calc_pagina_do_indice(3, 4));
    TEST_ASSERT_EQUAL_UINT(1, ui_calc_pagina_do_indice(4, 4));   /* fronteira */
    TEST_ASSERT_EQUAL_UINT(2, ui_calc_pagina_do_indice(11, 4));
    TEST_ASSERT_EQUAL_UINT(11, ui_calc_pagina_do_indice(11, 1));
}

void test_grade_de_cada_densidade(void) {
    int c, l;
    ui_calc_grade(1, &c, &l);   TEST_ASSERT_EQUAL_INT(1, c); TEST_ASSERT_EQUAL_INT(1, l);
    ui_calc_grade(4, &c, &l);   TEST_ASSERT_EQUAL_INT(2, c); TEST_ASSERT_EQUAL_INT(2, l);
    ui_calc_grade(6, &c, &l);   TEST_ASSERT_EQUAL_INT(3, c); TEST_ASSERT_EQUAL_INT(2, l);
    ui_calc_grade(12, &c, &l);  TEST_ASSERT_EQUAL_INT(4, c); TEST_ASSERT_EQUAL_INT(3, l);
}

void test_largura_da_grade(void) {
    TEST_ASSERT_EQUAL_INT(784, ui_calc_largura_grade(0));  /* 800 - 16 do puxador */
    TEST_ASSERT_EQUAL_INT(624, ui_calc_largura_grade(1));  /* menos 160 da coluna */
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_densidade_invalida_cai_no_default);
    RUN_TEST(test_paginas_do_caso_tipico);
    RUN_TEST(test_ultima_pagina_incompleta);
    RUN_TEST(test_sem_sensores_ainda_ha_uma_pagina);
    RUN_TEST(test_pagina_do_indice);
    RUN_TEST(test_grade_de_cada_densidade);
    RUN_TEST(test_largura_da_grade);
    return UNITY_END();
}
```

- [ ] **Step 2: Rodar e ver falhar**

Run: `pio test -e native -f test_ui_calc`
Expected: FAIL — `ui/ui_calc.h` não existe.

- [ ] **Step 3: Implementar**

`src/ui/ui_calc.h`:

```c
/*
 * Geometria do dashboard. Sem LVGL, sem estado — so contas.
 * Isolado assim porque e onde vivem os erros de fronteira (ultima pagina
 * incompleta, zero sensores, densidade invalida), e esses testam-se no host.
 */
#pragma once

#include <stddef.h>

#define UI_LARGURA_PAINEL 800
#define UI_LARGURA_PUXADOR 16
#define UI_LARGURA_COL_ALARMES 160

int    ui_calc_densidade_valida(int densidade);
size_t ui_calc_paginas(size_t n_sensores, int densidade);
size_t ui_calc_pagina_do_indice(size_t indice, int densidade);
void   ui_calc_grade(int densidade, int *colunas, int *linhas);
int    ui_calc_largura_grade(int tem_alarme);
```

`src/ui/ui_calc.c`:

```c
#include "ui/ui_calc.h"

int ui_calc_densidade_valida(int densidade) {
    switch (densidade) {
        case 1: case 4: case 6: case 12: return densidade;
        default: return 4;
    }
}

size_t ui_calc_paginas(size_t n_sensores, int densidade) {
    int d = ui_calc_densidade_valida(densidade);
    if (n_sensores == 0) return 1;
    return (n_sensores + (size_t)d - 1) / (size_t)d;
}

size_t ui_calc_pagina_do_indice(size_t indice, int densidade) {
    return indice / (size_t)ui_calc_densidade_valida(densidade);
}

void ui_calc_grade(int densidade, int *colunas, int *linhas) {
    switch (ui_calc_densidade_valida(densidade)) {
        case 1:  *colunas = 1; *linhas = 1; break;
        case 6:  *colunas = 3; *linhas = 2; break;
        case 12: *colunas = 4; *linhas = 3; break;
        default: *colunas = 2; *linhas = 2; break;
    }
}

int ui_calc_largura_grade(int tem_alarme) {
    int l = UI_LARGURA_PAINEL - UI_LARGURA_PUXADOR;
    if (tem_alarme) l -= UI_LARGURA_COL_ALARMES;
    return l;
}
```

- [ ] **Step 4: Rodar e ver passar**

Run: `pio test -e native -f test_ui_calc`
Expected: PASS, 7 testes.

- [ ] **Step 5: Commit**

```bash
git add src/ui/ui_calc.c src/ui/ui_calc.h test/test_ui_calc
git commit -m "feat: pure dashboard geometry with host tests"
```

---

### Task 2: Shell — barra, rodapé, puxador e páginas

Repõe a compilação. No fim desta task o painel volta a acender, com o shell do spec e uma página vazia.

**Files:**
- Modify: `lv_conf.h`
- Modify: `src/ui/ui.h`
- Modify: `src/ui/ui_interno.h`
- Modify: `src/ui/ui.c`

**Interfaces:**
- Consumes: `ui_calc_*` (Task 1).
- Produces:
  - `void ui_lock(void); void ui_unlock(void);`
  - `void ui_iniciar(void);`
  - `void ui_atualizar_status(int wifi_ok, int mqtt_ok, unsigned long sd_livre_kb, const char *hora);`
  - `lv_obj_t *ui_camada_conteudo(void);` — o pai onde dashboard, gaveta e coluna se montam.

- [ ] **Step 1: Acrescentar a fonte 40 ao `lv_conf.h`**

A densidade 6 usa 40 px e ela ainda não está ligada. Em `lv_conf.h`, junto às outras:

```c
#define LV_FONT_MONTSERRAT_40 1
```

- [ ] **Step 2: Reduzir `ui_interno.h` ao que o shell precisa**

Substituir o conteúdo de `src/ui/ui_interno.h` por:

```c
/* Partilhado entre os ui_*.c. O resto do firmware so conhece ui.h. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "lvgl.h"

#define UI_MAX_SENSORES 24
#define UI_HIST 60

typedef struct {
    bool usado;
    char sensor_id[48];
    char area_id[48];
    char unidade[16];

    int tem_min, tem_max;
    double limite_min, limite_max;

    double valor;
    char status[24];
    int em_alarme;
    uint32_t atualizado_ms;

    /* valor x10 para caber no int32 do lv_chart sem perder a decima */
    int32_t hist[UI_HIST];
    size_t n_hist, proximo_hist;

    lv_obj_t *tile, *rot_valor, *rot_faixa, *rot_estado;
} ui_sensor_t;

extern ui_sensor_t ui_sensores[UI_MAX_SENSORES];
extern size_t ui_n_sensores;

void ui_lock(void);
void ui_unlock(void);
uint32_t ui_agora_ms(void);

ui_sensor_t *ui_buscar_sensor(const char *sensor_id);
lv_obj_t *ui_camada_conteudo(void);

/* Marca actividade do dedo: congela carrossel e esteira (U8 do spec). */
void ui_marcar_toque(void);
int  ui_movimento_permitido(void);
```

- [ ] **Step 3: Reduzir `ui.h` ao que existe nesta task**

Substituir `src/ui/ui.h` por:

```c
#pragma once

/*
 * API da UI do coletor. Todas as funcoes sao seguras de chamar de qualquer
 * tarefa: pegam o mutex do LVGL por dentro.
 *
 * Spec: docs/superpowers/specs/2026-07-28-ui-coletor-dashboard-design.md
 */

#include <stdint.h>

void ui_iniciar(void);

void ui_atualizar_status(int wifi_ok, int mqtt_ok, unsigned long sd_livre_kb,
                         const char *hora);
```

- [ ] **Step 4: Reescrever o shell no `ui.c`**

Em `src/ui/ui.c`, **manter intactas** as funções de hardware (`i2c_iniciar`, `resetar_painel_e_toque`, `painel_iniciar`, `toque_iniciar`, `pintar`, `descarregar`, `ler_toque`) e o `lvgl_iniciar` até à criação dos buffers. Substituir tudo o que vem depois de `/* ---- shell ---- */` por:

```c
/* ---------------------------------------------------------------- shell --- */

ui_sensor_t ui_sensores[UI_MAX_SENSORES];
size_t ui_n_sensores;

static SemaphoreHandle_t trava;
static lv_obj_t *conteudo;
static lv_obj_t *rot_wifi, *rot_mqtt, *rot_sd, *rot_hora;
static uint32_t ultimo_toque_ms;

void ui_lock(void) { xSemaphoreTakeRecursive(trava, portMAX_DELAY); }
void ui_unlock(void) { xSemaphoreGiveRecursive(trava); }
uint32_t ui_agora_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }
lv_obj_t *ui_camada_conteudo(void) { return conteudo; }

void ui_marcar_toque(void) { ultimo_toque_ms = ui_agora_ms(); }

/* Retoma so RETOMA_MS depois do ultimo toque. Enquanto o dedo anda na tela,
 * nada se mexe — alvo em movimento faz abrir o alarme errado. */
#define RETOMA_MS 15000
int ui_movimento_permitido(void) {
    return (ui_agora_ms() - ultimo_toque_ms) > RETOMA_MS;
}

ui_sensor_t *ui_buscar_sensor(const char *sensor_id) {
    for (size_t i = 0; i < ui_n_sensores; i++) {
        if (ui_sensores[i].usado && strcmp(ui_sensores[i].sensor_id, sensor_id) == 0) {
            return &ui_sensores[i];
        }
    }
    return NULL;
}

static void montar_barra_superior(lv_obj_t *tela) {
    lv_obj_t *barra = lv_obj_create(tela);
    lv_obj_set_size(barra, UI_LARGURA_PAINEL, ALTURA_BARRA);
    lv_obj_align(barra, LV_ALIGN_TOP_MID, 0, 0);
    ui_estilo_cartao(barra);
    lv_obj_set_style_radius(barra, 0, 0);
    lv_obj_set_style_border_side(barra, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_pad_hor(barra, 14, 0);

    rot_wifi = ui_rotulo(barra, LV_SYMBOL_WIFI " --", &lv_font_montserrat_16, COR_OFFLINE);
    lv_obj_align(rot_wifi, LV_ALIGN_LEFT_MID, 0, 0);
    rot_mqtt = ui_rotulo(barra, LV_SYMBOL_UPLOAD " --", &lv_font_montserrat_16, COR_OFFLINE);
    lv_obj_align(rot_mqtt, LV_ALIGN_LEFT_MID, 110, 0);
    rot_sd = ui_rotulo(barra, LV_SYMBOL_SD_CARD " --", &lv_font_montserrat_16, COR_TEXTO_FRACO);
    lv_obj_align(rot_sd, LV_ALIGN_LEFT_MID, 230, 0);
    rot_hora = ui_rotulo(barra, "--:--:--", &lv_font_montserrat_20, COR_TEXTO);
    lv_obj_align(rot_hora, LV_ALIGN_RIGHT_MID, 0, 0);
}

static void montar_rodape(lv_obj_t *tela) {
    lv_obj_t *rodape = lv_obj_create(tela);
    lv_obj_set_size(rodape, UI_LARGURA_PAINEL, ALTURA_RODAPE);
    lv_obj_align(rodape, LV_ALIGN_BOTTOM_MID, 0, 0);
    ui_estilo_cartao(rodape);
    lv_obj_set_style_radius(rodape, 0, 0);
    lv_obj_set_style_border_side(rodape, LV_BORDER_SIDE_TOP, 0);
    lv_obj_set_style_pad_hor(rodape, 14, 0);

    lv_obj_t *id = ui_rotulo(rodape, "COL-TEST-01", &lv_font_montserrat_16, COR_TEXTO_FRACO);
    lv_obj_align(id, LV_ALIGN_LEFT_MID, 0, 0);
}

/* Puxador da gaveta: 16 px, sempre visivel. A gaveta em si e a Task 6 —
 * aqui fica so a coluna reservada, para a largura da grade ja bater com o
 * ui_calc_largura_grade desde o inicio. */
static void montar_puxador(lv_obj_t *tela) {
    lv_obj_t *p = lv_obj_create(tela);
    lv_obj_set_size(p, UI_LARGURA_PUXADOR, ALTURA_CONTEUDO);
    lv_obj_align(p, LV_ALIGN_TOP_LEFT, 0, ALTURA_BARRA);
    ui_estilo_cartao(p);
    lv_obj_set_style_radius(p, 0, 0);
    lv_obj_set_style_border_side(p, LV_BORDER_SIDE_RIGHT, 0);
    lv_obj_set_style_pad_all(p, 0, 0);

    lv_obj_t *marca = lv_obj_create(p);
    lv_obj_set_size(marca, 2, 52);
    lv_obj_set_style_bg_color(marca, lv_color_hex(0x4B525C), 0);
    lv_obj_set_style_border_width(marca, 0, 0);
    lv_obj_set_style_radius(marca, 1, 0);
    lv_obj_center(marca);
}

static void montar_shell(void) {
    lv_obj_t *tela = lv_screen_active();
    lv_obj_set_style_bg_color(tela, lv_color_hex(COR_FUNDO), 0);
    lv_obj_set_style_pad_all(tela, 0, 0);
    lv_obj_clear_flag(tela, LV_OBJ_FLAG_SCROLLABLE);

    montar_barra_superior(tela);
    montar_rodape(tela);
    montar_puxador(tela);

    conteudo = lv_obj_create(tela);
    lv_obj_set_size(conteudo, UI_LARGURA_PAINEL - UI_LARGURA_PUXADOR, ALTURA_CONTEUDO);
    lv_obj_align(conteudo, LV_ALIGN_TOP_LEFT, UI_LARGURA_PUXADOR, ALTURA_BARRA);
    lv_obj_set_style_bg_opa(conteudo, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(conteudo, 0, 0);
    lv_obj_set_style_pad_all(conteudo, 0, 0);
    lv_obj_clear_flag(conteudo, LV_OBJ_FLAG_SCROLLABLE);

    ui_rotulo(conteudo, "Sentinela", &lv_font_montserrat_28, COR_TEXTO_FRACO);
    lv_obj_center(lv_obj_get_child(conteudo, 0));
}

static void tarefa_lvgl(void *arg) {
    while (1) {
        ui_lock();
        uint32_t espera = lv_timer_handler();
        ui_unlock();
        if (espera > 20) espera = 20;
        vTaskDelay(pdMS_TO_TICKS(espera < 5 ? 5 : espera));
    }
}

void ui_atualizar_status(int wifi_ok, int mqtt_ok, unsigned long sd_livre_kb,
                         const char *hora) {
    ui_lock();
    lv_label_set_text_fmt(rot_wifi, LV_SYMBOL_WIFI " %s", wifi_ok ? "OK" : "--");
    lv_obj_set_style_text_color(rot_wifi, lv_color_hex(wifi_ok ? COR_OK : COR_OFFLINE), 0);
    lv_label_set_text_fmt(rot_mqtt, LV_SYMBOL_UPLOAD " %s", mqtt_ok ? "OK" : "--");
    lv_obj_set_style_text_color(rot_mqtt, lv_color_hex(mqtt_ok ? COR_OK : COR_OFFLINE), 0);
    lv_label_set_text_fmt(rot_sd, LV_SYMBOL_SD_CARD " %lu MB", sd_livre_kb / 1024UL);
    lv_label_set_text(rot_hora, hora ? hora : "--:--:--");
    ui_unlock();
}
```

No `ui_iniciar`, criar o mutex **antes** de tudo:

```c
void ui_iniciar(void) {
    trava = xSemaphoreCreateRecursiveMutex();
    ESP_ERROR_CHECK(trava ? ESP_OK : ESP_ERR_NO_MEM);

    i2c_iniciar();
    resetar_painel_e_toque();
    painel_iniciar();
    toque_iniciar();

    pintar(0x001F);
    exio_definir(EXIO2_LCD_BL, 1);

    lvgl_iniciar();   /* termina em montar_shell() + xTaskCreate(tarefa_lvgl,...) */
    ESP_LOGI(TAG, "shell pronto");
}
```

No `ler_toque`, chamar `ui_marcar_toque()` sempre que houver ponto:

```c
    if (erro == ESP_OK &&
        esp_lcd_touch_get_data(toque, &ponto, &n, 1) == ESP_OK && n > 0) {
        dados->point.x = ponto.x;
        dados->point.y = ponto.y;
        dados->state = LV_INDEV_STATE_PRESSED;
        ui_marcar_toque();
    } else {
        dados->state = LV_INDEV_STATE_RELEASED;
    }
```

Acrescentar aos includes de `ui.c`: `#include "ui_calc.h"`.

Apagar `src/ui/ui_dashboard.c` — a Task 3 escreve-o de novo, contra o spec:

```bash
git rm -f --ignore-unmatch src/ui/ui_dashboard.c
rm -f src/ui/ui_dashboard.c
```

- [ ] **Step 5: Compilar e gravar**

Run (PowerShell): `& "$env:USERPROFILE\.platformio\penv\Scripts\pio.exe" run -e coletor -t upload`
Expected: SUCCESS, `Hash of data verified`.

- [ ] **Step 6: Confirmar com os olhos**

Ler a série 8 s. Expected no console: `shell pronto` e `[coletor] vivo`.
**Pedir ao Afonso para olhar para o painel.** Expected: fundo grafite, barra em cima com WiFi/MQTT/SD a cinzento e hora à direita, rodapé em baixo com `COL-TEST-01`, e a faixa estreita do puxador colada à borda esquerda com a marca vertical.

- [ ] **Step 7: Commit**

```bash
git add lv_conf.h src/ui/ui.c src/ui/ui.h src/ui/ui_interno.h
git commit -m "feat: dashboard shell with top bar, footer and drawer handle"
```

---

### Task 3: Grade com densidade e paginação

**Files:**
- Create: `src/ui/ui_dashboard.c`
- Create: `src/ui/ui_mock.c`
- Modify: `src/ui/ui.h`, `src/ui/ui_interno.h`, `src/ui/ui.c`, `src/app/main.c`

**Interfaces:**
- Consumes: `ui_calc_*`, `ui_camada_conteudo`.
- Produces:
  - `void ui_registrar_sensor(const char *sensor_id, const char *area_id, const char *unidade, int tem_min, double limite_min, int tem_max, double limite_max);`
  - `void ui_atualizar_leitura(const char *sensor_id, double valor, const char *unidade, const char *status, int em_alarme, int tem_min, double limite_min, int tem_max, double limite_max);`
  - `void ui_definir_densidade(int tiles_por_pagina);`
  - `void ui_dashboard_criar(lv_obj_t *pai);` *(interno)*
  - `void ui_dashboard_reconstruir(void);` *(interno)*
  - `void ui_dashboard_refletir(ui_sensor_t *s);` *(interno)*
  - `void ui_mock_iniciar(void);`

- [ ] **Step 1: Acrescentar as declarações**

Em `src/ui/ui.h`:

```c
void ui_registrar_sensor(const char *sensor_id, const char *area_id,
                         const char *unidade, int tem_min, double limite_min,
                         int tem_max, double limite_max);

/* `status` e o status_leitura do contrato: "ok", "sensor_offline", ...
 * Diferente de "ok" pinta o tile de cinza e congela o ultimo valor. */
void ui_atualizar_leitura(const char *sensor_id, double valor, const char *unidade,
                          const char *status, int em_alarme,
                          int tem_min, double limite_min,
                          int tem_max, double limite_max);

void ui_definir_densidade(int tiles_por_pagina);
void ui_mock_iniciar(void);
```

Em `src/ui/ui_interno.h`:

```c
void ui_dashboard_criar(lv_obj_t *pai);
void ui_dashboard_reconstruir(void);
void ui_dashboard_refletir(ui_sensor_t *s);
extern int ui_densidade;
```

- [ ] **Step 2: Escrever `src/ui/ui_dashboard.c`**

```c
/*
 * Grade de sensores com densidade configuravel e paginacao derivada.
 *
 * Hierarquia deliberada: o valor domina, o sensor_id identifica, a faixa
 * contextualiza, e o estado so aparece quando e mau. Tile normal nao escreve
 * "OK" — ruido constante ensina o olho a ignorar, e depois o alarme tambem
 * passa despercebido.
 */
#include <stdio.h>
#include <string.h>

#include "ui.h"
#include "ui_calc.h"
#include "ui_interno.h"
#include "ui_tema.h"

int ui_densidade = 4;

static lv_obj_t *paginador;   /* lv_tileview: uma coluna por pagina */
static lv_obj_t *paginas[UI_MAX_SENSORES];
static size_t n_paginas;

static const lv_font_t *fonte_do_valor(int densidade) {
    switch (ui_calc_densidade_valida(densidade)) {
        case 1:  return &lv_font_montserrat_48;  /* 96 px chega na Task 10 */
        case 6:  return &lv_font_montserrat_40;
        case 12: return &lv_font_montserrat_28;
        default: return &lv_font_montserrat_48;
    }
}

static void ao_tocar_tile(lv_event_t *ev) {
    (void)ev; /* abre o detalhe na Task 9 */
}

static void criar_tile(ui_sensor_t *s, lv_obj_t *pagina, int larg, int alt) {
    s->tile = lv_obj_create(pagina);
    lv_obj_set_size(s->tile, larg, alt);
    ui_estilo_cartao(s->tile);
    lv_obj_add_flag(s->tile, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s->tile, ao_tocar_tile, LV_EVENT_CLICKED, s);

    lv_obj_t *id = ui_rotulo(s->tile, s->sensor_id, &lv_font_montserrat_16, COR_TEXTO_FRACO);
    lv_obj_align(id, LV_ALIGN_TOP_LEFT, 0, 0);

    s->rot_estado = ui_rotulo(s->tile, "", &lv_font_montserrat_16, COR_ALARME);
    lv_obj_align(s->rot_estado, LV_ALIGN_TOP_RIGHT, 0, 0);

    s->rot_valor = ui_rotulo(s->tile, "--", fonte_do_valor(ui_densidade), COR_TEXTO);
    lv_obj_align(s->rot_valor, LV_ALIGN_LEFT_MID, 0, 4);

    s->rot_faixa = ui_rotulo(s->tile, "", &lv_font_montserrat_16, COR_TEXTO_FRACO);
    lv_obj_align(s->rot_faixa, LV_ALIGN_BOTTOM_LEFT, 0, 0);
}

void ui_dashboard_criar(lv_obj_t *pai) {
    paginador = lv_tileview_create(pai);
    lv_obj_set_size(paginador, lv_pct(100), lv_pct(100));
    lv_obj_set_style_bg_opa(paginador, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(paginador, 0, 0);
    ui_dashboard_reconstruir();
}

/* Chamada quando muda a densidade ou entra/sai um sensor. Refaz a grade toda:
 * e barato (dezenas de objectos) e evita estado incremental que se desalinha. */
void ui_dashboard_reconstruir(void) {
    if (!paginador) return;
    lv_obj_clean(paginador);
    for (size_t i = 0; i < UI_MAX_SENSORES; i++) ui_sensores[i].tile = NULL;

    int d = ui_calc_densidade_valida(ui_densidade);
    int colunas, linhas;
    ui_calc_grade(d, &colunas, &linhas);

    /* A largura da grade nao depende ainda da coluna de alarmes (Task 5). */
    int larg_area = ui_calc_largura_grade(0);
    const int gap = 8;
    int larg = (larg_area - gap * (colunas + 1)) / colunas;
    int alt = (ALTURA_CONTEUDO - gap * (linhas + 1)) / linhas;

    n_paginas = ui_calc_paginas(ui_n_sensores, d);

    for (size_t p = 0; p < n_paginas; p++) {
        paginas[p] = lv_tileview_add_tile(paginador, (uint8_t)p, 0, LV_DIR_HOR);
        lv_obj_set_style_pad_all(paginas[p], gap, 0);
        lv_obj_set_style_pad_gap(paginas[p], gap, 0);
        lv_obj_set_flex_flow(paginas[p], LV_FLEX_FLOW_ROW_WRAP);
        lv_obj_clear_flag(paginas[p], LV_OBJ_FLAG_SCROLLABLE);
    }

    if (ui_n_sensores == 0) {
        lv_obj_t *aviso = ui_rotulo(paginas[0],
            "Sem sensores na configuracao\nAguardando config do Odoo",
            &lv_font_montserrat_20, COR_TEXTO_FRACO);
        lv_obj_set_style_text_align(aviso, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_center(aviso);
        return;
    }

    for (size_t i = 0; i < ui_n_sensores; i++) {
        size_t p = ui_calc_pagina_do_indice(i, d);
        criar_tile(&ui_sensores[i], paginas[p], larg, alt);
        ui_dashboard_refletir(&ui_sensores[i]);
    }
}

/* Limite ausente escreve travessao, como a linha de alarme do contrato faz. */
static void formatar_faixa(const ui_sensor_t *s, char *saida, size_t max) {
    char lo[24] = "--", hi[24] = "--";
    if (s->tem_min) snprintf(lo, sizeof lo, "%.1f", s->limite_min);
    if (s->tem_max) snprintf(hi, sizeof hi, "%.1f", s->limite_max);
    snprintf(saida, max, "%s ... %s %s", lo, hi, s->unidade);
}

void ui_dashboard_refletir(ui_sensor_t *s) {
    if (!s->tile) return;

    int offline = strcmp(s->status, "ok") != 0;

    char faixa[64];
    formatar_faixa(s, faixa, sizeof faixa);
    lv_label_set_text(s->rot_faixa, faixa);

    if (s->n_hist == 0) {
        lv_label_set_text(s->rot_valor, "--");
    } else {
        lv_label_set_text_fmt(s->rot_valor, "%.1f", s->valor);
    }

    uint32_t cor_valor = COR_TEXTO, cor_fundo = COR_SUPERFICIE, cor_borda = COR_BORDA;
    const char *estado = "";

    if (offline) {
        /* Cinza, mantendo o ultimo valor: e informacao, o travessao nao e. */
        cor_valor = COR_OFFLINE;
        cor_borda = COR_OFFLINE;
        estado = s->status;
    } else if (s->em_alarme) {
        cor_valor = COR_ALARME;
        cor_fundo = COR_ALARME_FUNDO;
        cor_borda = COR_ALARME;
        /* Texto alem da cor: quem nao distingue vermelho le o motivo. */
        estado = (s->tem_min && s->valor < s->limite_min) ? "ABAIXO" : "ACIMA";
    }

    lv_obj_set_style_text_color(s->rot_valor, lv_color_hex(cor_valor), 0);
    lv_obj_set_style_bg_color(s->tile, lv_color_hex(cor_fundo), 0);
    lv_obj_set_style_border_color(s->tile, lv_color_hex(cor_borda), 0);
    lv_obj_set_style_border_width(s->tile, (offline || s->em_alarme) ? 2 : 1, 0);
    lv_label_set_text(s->rot_estado, estado);
    lv_obj_set_style_text_color(s->rot_estado,
                                lv_color_hex(offline ? COR_OFFLINE : COR_ALARME), 0);
}
```

- [ ] **Step 3: API pública no `ui.c`**

Acrescentar ao fim de `src/ui/ui.c` (e `#include <math.h>` no topo):

```c
void ui_registrar_sensor(const char *sensor_id, const char *area_id,
                         const char *unidade, int tem_min, double limite_min,
                         int tem_max, double limite_max) {
    ui_lock();
    if (ui_n_sensores < UI_MAX_SENSORES) {
        ui_sensor_t *s = &ui_sensores[ui_n_sensores++];
        memset(s, 0, sizeof *s);
        s->usado = true;
        snprintf(s->sensor_id, sizeof s->sensor_id, "%s", sensor_id);
        snprintf(s->area_id, sizeof s->area_id, "%s", area_id ? area_id : "");
        snprintf(s->unidade, sizeof s->unidade, "%s", unidade ? unidade : "");
        snprintf(s->status, sizeof s->status, "%s", "sem_leitura");
        s->tem_min = tem_min; s->limite_min = limite_min;
        s->tem_max = tem_max; s->limite_max = limite_max;
        ui_dashboard_reconstruir();
    }
    ui_unlock();
}

void ui_atualizar_leitura(const char *sensor_id, double valor, const char *unidade,
                          const char *status, int em_alarme,
                          int tem_min, double limite_min,
                          int tem_max, double limite_max) {
    ui_lock();
    ui_sensor_t *s = ui_buscar_sensor(sensor_id);
    if (s) {
        if (status && strcmp(status, "ok") == 0) {
            s->valor = valor;
            s->hist[s->proximo_hist] = (int32_t)lround(valor * 10.0);
            s->proximo_hist = (s->proximo_hist + 1) % UI_HIST;
            if (s->n_hist < UI_HIST) s->n_hist++;
        }
        if (unidade && *unidade) snprintf(s->unidade, sizeof s->unidade, "%s", unidade);
        snprintf(s->status, sizeof s->status, "%s", status ? status : "");
        s->em_alarme = em_alarme;
        s->tem_min = tem_min; s->limite_min = limite_min;
        s->tem_max = tem_max; s->limite_max = limite_max;
        s->atualizado_ms = ui_agora_ms();
        ui_dashboard_refletir(s);
    }
    ui_unlock();
}

void ui_definir_densidade(int tiles_por_pagina) {
    ui_lock();
    ui_densidade = ui_calc_densidade_valida(tiles_por_pagina);
    ui_dashboard_reconstruir();
    ui_unlock();
}
```

E em `montar_shell`, trocar o rótulo "Sentinela" por:

```c
    ui_dashboard_criar(conteudo);
```

- [ ] **Step 4: Gerador de leituras falsas**

`src/ui/ui_mock.c`:

```c
/*
 * Gerador de leituras falsas — anda atras da MESMA interface que o leitor
 * real da Task 9 vai usar. Quando ele chegar, troca-se a fonte e as telas nao
 * dao pela diferenca. Mock que se deita fora e desperdicio; mock atras da
 * interface certa e a interface a ser escrita mais cedo.
 */
#include <math.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "ui.h"

typedef struct {
    const char *id, *area, *unidade;
    double base, amplitude, lmin, lmax;
} mock_sensor_t;

static const mock_sensor_t SENSORES[] = {
    {"CAM-01", "Camara Fria 1", "C", -18.0, 1.5, -20.0, -15.0},
    {"CAM-02", "Camara Fria 1", "C", -18.5, 1.5, -20.0, -15.0},
    {"CAM-03", "Camara Fria 2", "C", -19.0, 1.2, -20.0, -15.0},
    {"CAM-04", "Camara Fria 2", "C", -17.5, 1.8, -20.0, -15.0},
    {"CAM-05", "Camara Fria 3", "C", -18.2, 1.4, -20.0, -15.0},
    {"CAM-06", "Camara Fria 3", "C", -16.8, 2.0, -20.0, -15.0},
    {"AMB-01", "Sala Tecnica",  "C",  22.0, 2.0,  15.0,  25.0},
    {"AMB-02", "Sala Tecnica",  "C",  21.5, 2.0,  15.0,  25.0},
    {"AMB-03", "Deposito",      "C",  23.0, 2.5,  15.0,  25.0},
    {"AMB-04", "Deposito",      "C",  21.0, 2.0,  15.0,  25.0},
    {"EST-01", "Estufa",     "bar",   4.2, 1.0,   2.0,   8.0},
    {"EST-02", "Estufa",     "bar",   5.1, 1.5,   2.0,   8.0},
};
#define N_MOCK (sizeof SENSORES / sizeof SENSORES[0])

static void tarefa_mock(void *arg) {
    for (size_t i = 0; i < N_MOCK; i++) {
        ui_registrar_sensor(SENSORES[i].id, SENSORES[i].area, SENSORES[i].unidade,
                            1, SENSORES[i].lmin, 1, SENSORES[i].lmax);
    }

    unsigned t = 0;
    while (1) {
        for (size_t i = 0; i < N_MOCK; i++) {
            const mock_sensor_t *m = &SENSORES[i];
            /* Fase por sensor para os valores nao subirem todos juntos. */
            double v = m->base + m->amplitude * sin((t + i * 7) * 0.15);
            int alarme = (m->lmin > v) || (v > m->lmax);
            ui_atualizar_leitura(m->id, v, m->unidade, "ok", alarme,
                                 1, m->lmin, 1, m->lmax);
        }
        ui_atualizar_status(1, 1, 7 * 1024 * 1024, "14:32:07");
        t++;
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}

void ui_mock_iniciar(void) {
    xTaskCreate(tarefa_mock, "mock", 4096, NULL, 3, NULL);
}
```

- [ ] **Step 5: Ligar no `main.c`**

`src/app/main.c`:

```c
#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "ui/ui.h"

void app_main(void) {
    ui_iniciar();
    ui_mock_iniciar();
    while (1) {
        printf("[coletor] vivo\n");
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
```

- [ ] **Step 6: Compilar, gravar e confirmar com os olhos**

Run (PowerShell): `& "$env:USERPROFILE\.platformio\penv\Scripts\pio.exe" run -e coletor -t upload`
Expected: SUCCESS.

**Pedir ao Afonso para olhar.** Expected: quatro tiles em 2×2, valores a mudar a cada segundo, faixa por baixo de cada valor. Deslizar na horizontal passa para a página 2 e depois a 3. Quando um valor sai da faixa, o tile fica vermelho com `ACIMA` ou `ABAIXO`.

- [ ] **Step 7: Testar as outras densidades**

Trocar temporariamente a chamada no `main.c` para `ui_definir_densidade(12);` depois de `ui_mock_iniciar()`, gravar, e confirmar que aparecem 12 tiles em 4×3 numa só página. Repetir com `6` e com `1`. Repor `4` no fim.
Expected: em nenhuma densidade os tiles se sobrepõem ou saem da área.

- [ ] **Step 8: Commit**

```bash
git add src/ui/ui_dashboard.c src/ui/ui_mock.c src/ui/ui.c src/ui/ui.h src/ui/ui_interno.h src/app/main.c
git commit -m "feat: sensor grid with configurable density and derived pagination"
```

---

### Task 4: Carrossel e congelamento ao toque

**Files:**
- Modify: `src/ui/ui_dashboard.c`, `src/ui/ui.h`, `src/ui/ui_interno.h`

**Interfaces:**
- Consumes: `ui_movimento_permitido` (Task 2).
- Produces:
  - `void ui_definir_ritmo(unsigned rotacao_s, unsigned retoma_s, unsigned esteira_px_s);`
  - `void ui_dashboard_ir_para_sensor(const char *sensor_id);` *(interno — usado pelo alarme na Task 5)*

- [ ] **Step 0: Corrigir dois defeitos que a Task 2 deixou (apanhados na revisão)**

Ambos estão no `src/ui/ui.c` e são meus, não de quem implementou a Task 2.

**Defeito 1 — o movimento fica bloqueado nos primeiros 15 s de boot.** `ultimo_toque_ms` nasce a `0`, e a conta `(ui_agora_ms() - 0) > 15000` é falsa até ao uptime chegar a 15 s. Ninguém tocou em nada, mas o carrossel não arranca.

**Defeito 2 — duas fontes de verdade para o mesmo valor.** `RETOMA_MS` está hardcoded no `ui.c`, e esta task introduz `ui_retoma_s`, que o Odoo configura (§7 do spec).

Correção única para os dois, em `src/ui/ui.c`. Apagar o `#define RETOMA_MS 15000` e substituir a função por:

```c
/* Zero significa "nunca ninguem tocou", nao "tocou no instante 0" — sem esta
 * distincao o movimento fica bloqueado ate aos ui_retoma_s de uptime. */
int ui_movimento_permitido(void) {
    if (ultimo_toque_ms == 0) return 1;
    return (ui_agora_ms() - ultimo_toque_ms) > ui_retoma_s * 1000;
}
```

`ui_retoma_s` passa a viver no `ui.c` (é quem a lê), declarada `extern` em `ui_interno.h` como abaixo.

- [ ] **Step 1: Declarações**

Em `src/ui/ui.h`:

```c
void ui_definir_ritmo(unsigned rotacao_s, unsigned retoma_s, unsigned esteira_px_s);
```

Em `src/ui/ui_interno.h`:

```c
void ui_dashboard_ir_para_sensor(const char *sensor_id);
extern unsigned ui_rotacao_s;
extern unsigned ui_retoma_s;
extern unsigned ui_esteira_px_s;
```

- [ ] **Step 2: Timer do carrossel em `ui_dashboard.c`**

```c
unsigned ui_rotacao_s = 8;
unsigned ui_retoma_s = 15;
unsigned ui_esteira_px_s = 32;

static lv_timer_t *timer_carrossel;
static size_t pagina_atual;
static uint32_t segurar_ate_ms;   /* alarme segura a pagina por um tempo */

static void ir_para_pagina(size_t p) {
    if (p >= n_paginas) return;
    pagina_atual = p;
    lv_tileview_set_tile_by_index(paginador, (uint32_t)p, 0, LV_ANIM_ON);
}

static void ao_bater_carrossel(lv_timer_t *t) {
    (void)t;
    /* Uma pagina so nao roda: movimento sem motivo distrai. */
    if (n_paginas < 2) return;
    if (ui_rotacao_s == 0) return;
    if (!ui_movimento_permitido()) return;
    if (ui_agora_ms() < segurar_ate_ms) return;
    ir_para_pagina((pagina_atual + 1) % n_paginas);
}

void ui_dashboard_ir_para_sensor(const char *sensor_id) {
    for (size_t i = 0; i < ui_n_sensores; i++) {
        if (strcmp(ui_sensores[i].sensor_id, sensor_id) == 0) {
            ir_para_pagina(ui_calc_pagina_do_indice(i, ui_densidade));
            /* Segura, mas nao para sempre: enquanto o reconhecimento nao
             * existir, ficar preso aqui esconderia os outros 11 sensores.
             * O alarme continua visivel na coluna depois de o carrossel
             * seguir em frente — e para isso que a coluna existe. */
            segurar_ate_ms = ui_agora_ms() + ui_retoma_s * 1000;
            return;
        }
    }
}

void ui_definir_ritmo(unsigned rotacao_s, unsigned retoma_s, unsigned esteira_px_s) {
    ui_lock();
    ui_rotacao_s = rotacao_s;
    ui_retoma_s = retoma_s;
    ui_esteira_px_s = esteira_px_s;
    if (timer_carrossel) {
        lv_timer_set_period(timer_carrossel, (rotacao_s ? rotacao_s : 8) * 1000);
    }
    ui_unlock();
}
```

No fim de `ui_dashboard_criar`, criar o timer:

```c
    timer_carrossel = lv_timer_create(ao_bater_carrossel, ui_rotacao_s * 1000, NULL);
```

Em `ui_dashboard_reconstruir`, repor `pagina_atual = 0;` depois de recalcular `n_paginas`.

- [ ] **Step 3: Indicador de página no rodapé**

Em `ui.c`, guardar um rótulo do rodapé e uma função para o dashboard o actualizar. No `montar_rodape`:

```c
    rot_pagina = ui_rotulo(rodape, "1/1", &lv_font_montserrat_16, COR_TEXTO_FRACO);
    lv_obj_align(rot_pagina, LV_ALIGN_RIGHT_MID, 0, 0);
```

Declarar em `ui_interno.h` e definir em `ui.c`:

```c
void ui_mostrar_pagina(size_t atual, size_t total) {
    lv_label_set_text_fmt(rot_pagina, "%u/%u", (unsigned)(atual + 1), (unsigned)total);
}
```

Chamar de `ir_para_pagina` e do fim de `ui_dashboard_reconstruir`.

- [ ] **Step 4: Compilar, gravar e confirmar com os olhos**

**Pedir ao Afonso:** as páginas passam sozinhas a cada 8 s, o rodapé mostra `1/3`, `2/3`, `3/3`. Pousar o dedo no ecrã e segurar: o carrossel pára. Tirar o dedo: volta a andar cerca de 15 s depois.

- [ ] **Step 5: Commit**

```bash
git add src/ui/ui_dashboard.c src/ui/ui.c src/ui/ui.h src/ui/ui_interno.h
git commit -m "feat: page carousel with touch freeze and page indicator"
```

---

### Task 5: Coluna de alarmes com esteira

**Files:**
- Create: `src/ui/ui_alarmes.c`
- Modify: `src/ui/ui.h`, `src/ui/ui_interno.h`, `src/ui/ui.c`, `src/ui/ui_dashboard.c`, `src/ui/ui_mock.c`

**Interfaces:**
- Consumes: `ui_calc_largura_grade`, `ui_dashboard_ir_para_sensor`, `ui_movimento_permitido`.
- Produces:
  - `void ui_alarme_mostrar(const char *sensor_id, double valor, const char *tipo_violacao, unsigned long segundos);`
  - `void ui_alarme_esconder(const char *sensor_id);`
  - `void ui_alarmes_criar(lv_obj_t *pai);` *(interno)*

- [ ] **Step 1: Declarações**

Em `src/ui/ui.h`:

```c
void ui_alarme_mostrar(const char *sensor_id, double valor,
                       const char *tipo_violacao, unsigned long segundos);
void ui_alarme_esconder(const char *sensor_id);
```

Em `src/ui/ui_interno.h`:

```c
#define UI_MAX_ALARMES 24
#define UI_ALT_CARTAO 64
#define UI_GAP_CARTAO 8

void ui_alarmes_criar(lv_obj_t *pai);
int  ui_alarmes_ativos(void);
/* O dashboard chama isto para reflurar a grade quando a coluna entra/sai. */
void ui_dashboard_ajustar_largura(int tem_alarme);
```

- [ ] **Step 2: Escrever `src/ui/ui_alarmes.c`**

```c
/*
 * Coluna de alarmes: existe apenas enquanto ha alarme nao reconhecido.
 *
 * A mudanca de layout e deliberada e e SINAL — so acontece quando algo
 * aconteceu, e o movimento periferico chama o olho de quem passa.
 */
#include <stdio.h>
#include <string.h>

#include "ui.h"
#include "ui_calc.h"
#include "ui_interno.h"
#include "ui_tema.h"

typedef struct {
    bool usado;
    char sensor_id[48];
    char violacao[24];
    double valor;
    uint32_t desde_ms;
    lv_obj_t *cartao;
} alarme_t;

static alarme_t alarmes[UI_MAX_ALARMES];
static size_t n_alarmes;

static lv_obj_t *coluna, *janela, *fita;
static lv_timer_t *timer_esteira;
static int deslocamento;

int ui_alarmes_ativos(void) { return (int)n_alarmes; }

static void ao_tocar_cartao(lv_event_t *ev) {
    (void)ev;  /* modal fica para depois — ver §8 do spec */
}

/* Esteira: rola continuamente enquanto houver mais cartoes do que cabem.
 * Com 5 ou menos fica parada — movimento sem motivo distrai. */
static void ao_bater_esteira(lv_timer_t *t) {
    (void)t;
    int cabem = ALTURA_CONTEUDO / (UI_ALT_CARTAO + UI_GAP_CARTAO);
    if ((int)n_alarmes <= cabem || ui_esteira_px_s == 0) {
        deslocamento = 0;
        lv_obj_set_y(fita, 0);
        return;
    }
    if (!ui_movimento_permitido()) return;

    int altura_total = (int)n_alarmes * (UI_ALT_CARTAO + UI_GAP_CARTAO);
    deslocamento -= 1;
    if (deslocamento <= -altura_total) deslocamento = 0;
    lv_obj_set_y(fita, deslocamento);
}

static void reconstruir_fita(void) {
    lv_obj_clean(fita);
    for (size_t i = 0; i < n_alarmes; i++) {
        alarme_t *a = &alarmes[i];
        lv_obj_t *c = lv_obj_create(fita);
        lv_obj_set_size(c, UI_LARGURA_COL_ALARMES - 16, UI_ALT_CARTAO);
        ui_estilo_cartao(c);
        lv_obj_set_style_bg_color(c, lv_color_hex(COR_ALARME_FUNDO), 0);
        lv_obj_set_style_border_color(c, lv_color_hex(COR_ALARME), 0);
        lv_obj_set_style_border_side(c, LV_BORDER_SIDE_LEFT, 0);
        lv_obj_set_style_border_width(c, 3, 0);
        lv_obj_set_style_pad_all(c, 5, 0);
        lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(c, ao_tocar_cartao, LV_EVENT_CLICKED, a);

        lv_obj_t *id = ui_rotulo(c, a->sensor_id, &lv_font_montserrat_16, COR_ALARME);
        lv_obj_align(id, LV_ALIGN_TOP_LEFT, 0, 0);

        char linha[48];
        snprintf(linha, sizeof linha, "%.1f", a->valor);
        lv_obj_t *v = ui_rotulo(c, linha, &lv_font_montserrat_20, COR_TEXTO);
        lv_obj_align(v, LV_ALIGN_LEFT_MID, 0, 0);

        unsigned min = (ui_agora_ms() - a->desde_ms) / 60000U;
        snprintf(linha, sizeof linha, "%s - %u min", a->violacao, min);
        lv_obj_t *d = ui_rotulo(c, linha, &lv_font_montserrat_16, COR_TEXTO_FRACO);
        lv_obj_align(d, LV_ALIGN_BOTTOM_LEFT, 0, 0);

        a->cartao = c;
    }
    deslocamento = 0;
    lv_obj_set_y(fita, 0);
}

static void atualizar_visibilidade(void) {
    int tem = n_alarmes > 0;
    if (tem) {
        lv_obj_clear_flag(coluna, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(coluna, LV_OBJ_FLAG_HIDDEN);
    }
    ui_dashboard_ajustar_largura(tem);
}

void ui_alarmes_criar(lv_obj_t *pai) {
    coluna = lv_obj_create(pai);
    lv_obj_set_size(coluna, UI_LARGURA_COL_ALARMES, ALTURA_CONTEUDO);
    lv_obj_align(coluna, LV_ALIGN_TOP_RIGHT, 0, 0);
    ui_estilo_cartao(coluna);
    lv_obj_set_style_radius(coluna, 0, 0);
    lv_obj_set_style_bg_color(coluna, lv_color_hex(0x20161A), 0);
    lv_obj_set_style_border_color(coluna, lv_color_hex(COR_ALARME), 0);
    lv_obj_set_style_border_side(coluna, LV_BORDER_SIDE_LEFT, 0);
    lv_obj_set_style_pad_all(coluna, 6, 0);

    lv_obj_t *tit = ui_rotulo(coluna, "ALARMES", &lv_font_montserrat_16, COR_ALARME);
    lv_obj_align(tit, LV_ALIGN_TOP_LEFT, 0, 0);

    janela = lv_obj_create(coluna);
    lv_obj_set_size(janela, UI_LARGURA_COL_ALARMES - 12, ALTURA_CONTEUDO - 34);
    lv_obj_align(janela, LV_ALIGN_TOP_LEFT, 0, 26);
    lv_obj_set_style_bg_opa(janela, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(janela, 0, 0);
    lv_obj_set_style_pad_all(janela, 0, 0);
    lv_obj_clear_flag(janela, LV_OBJ_FLAG_SCROLLABLE);

    fita = lv_obj_create(janela);
    lv_obj_set_width(fita, lv_pct(100));
    lv_obj_set_height(fita, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(fita, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(fita, 0, 0);
    lv_obj_set_style_pad_all(fita, 0, 0);
    lv_obj_set_style_pad_gap(fita, UI_GAP_CARTAO, 0);
    lv_obj_set_flex_flow(fita, LV_FLEX_FLOW_COLUMN);
    lv_obj_clear_flag(fita, LV_OBJ_FLAG_SCROLLABLE);

    timer_esteira = lv_timer_create(ao_bater_esteira, 1000 / 32, NULL);
    lv_obj_add_flag(coluna, LV_OBJ_FLAG_HIDDEN);
}

void ui_alarme_mostrar(const char *sensor_id, double valor,
                       const char *tipo_violacao, unsigned long segundos) {
    ui_lock();
    alarme_t *a = NULL;
    for (size_t i = 0; i < n_alarmes; i++) {
        if (strcmp(alarmes[i].sensor_id, sensor_id) == 0) { a = &alarmes[i]; break; }
    }
    if (!a && n_alarmes < UI_MAX_ALARMES) {
        /* Mais recente entra em cima: o alarme novo e o que ninguem viu. */
        for (size_t i = n_alarmes; i > 0; i--) alarmes[i] = alarmes[i - 1];
        a = &alarmes[0];
        n_alarmes++;
        memset(a, 0, sizeof *a);
        a->usado = true;
        snprintf(a->sensor_id, sizeof a->sensor_id, "%s", sensor_id);
        a->desde_ms = ui_agora_ms() - (uint32_t)(segundos * 1000UL);
        ui_dashboard_ir_para_sensor(sensor_id);
    }
    if (a) {
        a->valor = valor;
        snprintf(a->violacao, sizeof a->violacao, "%s", tipo_violacao ? tipo_violacao : "");
        reconstruir_fita();
        atualizar_visibilidade();
    }
    ui_unlock();
}

void ui_alarme_esconder(const char *sensor_id) {
    ui_lock();
    for (size_t i = 0; i < n_alarmes; i++) {
        if (strcmp(alarmes[i].sensor_id, sensor_id) == 0) {
            for (size_t j = i; j + 1 < n_alarmes; j++) alarmes[j] = alarmes[j + 1];
            n_alarmes--;
            reconstruir_fita();
            atualizar_visibilidade();
            break;
        }
    }
    ui_unlock();
}
```

- [ ] **Step 3: A grade reflui em `ui_dashboard.c`**

```c
static int com_alarme;

void ui_dashboard_ajustar_largura(int tem_alarme) {
    if (com_alarme == tem_alarme) return;
    com_alarme = tem_alarme;
    ui_dashboard_reconstruir();
}
```

E em `ui_dashboard_reconstruir`, trocar `ui_calc_largura_grade(0)` por `ui_calc_largura_grade(com_alarme)`, e a largura do `paginador`:

```c
    lv_obj_set_width(paginador, ui_calc_largura_grade(com_alarme));
```

- [ ] **Step 4: Criar a coluna no shell**

Em `montar_shell`, depois de `ui_dashboard_criar(conteudo);`:

```c
    ui_alarmes_criar(conteudo);
```

- [ ] **Step 5: O mock passa a disparar alarmes**

Em `ui_mock.c`, dentro do laço, depois do `ui_atualizar_leitura`:

```c
            if (alarme) {
                ui_alarme_mostrar(m->id, v, v > m->lmax ? "acima" : "abaixo", 0);
            } else {
                ui_alarme_esconder(m->id);
            }
```

- [ ] **Step 6: Compilar, gravar e confirmar com os olhos**

**Pedir ao Afonso:** com todos os sensores dentro da faixa, a coluna não existe e a grade ocupa a largura toda. Quando um sensor sai da faixa, a coluna aparece à direita, a grade encolhe, e o carrossel salta para a página daquele sensor. Com mais de 5 alarmes ao mesmo tempo, os cartões rolam para cima continuamente. Pousar o dedo pára a esteira.

- [ ] **Step 7: Commit**

```bash
git add src/ui/ui_alarmes.c src/ui/ui.c src/ui/ui.h src/ui/ui_interno.h src/ui/ui_dashboard.c src/ui/ui_mock.c
git commit -m "feat: conditional alarm column with continuous belt"
```

---

### Task 6: Gaveta lateral

**Files:**
- Create: `src/ui/ui_gaveta.c`
- Modify: `src/ui/ui_interno.h`, `src/ui/ui.c`

**Interfaces:**
- Produces:
  - `void ui_gaveta_criar(lv_obj_t *tela);` *(interno)*
  - `void ui_gaveta_abrir(void); void ui_gaveta_fechar(void);` *(interno)*
  - `void ui_gaveta_registrar_destino(const char *nome, const char *sufixo, lv_obj_t *tela, int ativo);` *(interno)*

- [ ] **Step 1: Declarações em `ui_interno.h`**

```c
#define UI_LARG_GAVETA 260

void ui_gaveta_criar(lv_obj_t *tela);
void ui_gaveta_abrir(void);
void ui_gaveta_fechar(void);
void ui_gaveta_registrar_destino(const char *nome, const char *sufixo,
                                 lv_obj_t *tela, int ativo);
void ui_mostrar_tela_cheia(lv_obj_t *tela);
void ui_voltar_ao_dashboard(void);
```

- [ ] **Step 2: Escrever `src/ui/ui_gaveta.c`**

```c
/*
 * Gaveta lateral esquerda. Fica na esquerda de proposito: a coluna de alarmes
 * vive na direita, e assim o gesto de abrir o menu nunca disputa o mesmo pixel
 * com o toque num cartao de alarme.
 *
 * O puxador e visivel e responde a TOQUE, nao so a arrasto — gesto invisivel
 * ninguem descobre, e um tecnico que nunca viu o painel tem de chegar ao
 * diagnostico.
 */
#include <string.h>

#include "ui_interno.h"
#include "ui_tema.h"

#define MAX_DESTINOS 6

typedef struct {
    char nome[24];
    char sufixo[16];
    lv_obj_t *tela;
    int ativo;
} destino_t;

static destino_t destinos[MAX_DESTINOS];
static size_t n_destinos;

static lv_obj_t *veu, *painel_gaveta, *lista;
static lv_obj_t *tela_cheia_atual;

void ui_gaveta_fechar(void) {
    lv_obj_add_flag(veu, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(painel_gaveta, LV_OBJ_FLAG_HIDDEN);
}

void ui_gaveta_abrir(void) {
    lv_obj_clear_flag(veu, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(painel_gaveta, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(veu);
    lv_obj_move_foreground(painel_gaveta);
}

void ui_mostrar_tela_cheia(lv_obj_t *tela) {
    ui_gaveta_fechar();
    if (tela_cheia_atual) lv_obj_add_flag(tela_cheia_atual, LV_OBJ_FLAG_HIDDEN);
    tela_cheia_atual = tela;
    lv_obj_clear_flag(tela, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(tela);
}

void ui_voltar_ao_dashboard(void) {
    if (tela_cheia_atual) {
        lv_obj_add_flag(tela_cheia_atual, LV_OBJ_FLAG_HIDDEN);
        tela_cheia_atual = NULL;
    }
}

static void ao_tocar_veu(lv_event_t *ev) { (void)ev; ui_gaveta_fechar(); }

static void ao_tocar_destino(lv_event_t *ev) {
    destino_t *d = lv_event_get_user_data(ev);
    if (d->ativo && d->tela) ui_mostrar_tela_cheia(d->tela);
}

void ui_gaveta_criar(lv_obj_t *tela) {
    veu = lv_obj_create(tela);
    lv_obj_set_size(veu, UI_LARGURA_PAINEL, 480);
    lv_obj_align(veu, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_obj_set_style_bg_color(veu, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(veu, LV_OPA_50, 0);
    lv_obj_set_style_border_width(veu, 0, 0);
    lv_obj_add_flag(veu, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(veu, ao_tocar_veu, LV_EVENT_CLICKED, NULL);
    lv_obj_add_flag(veu, LV_OBJ_FLAG_HIDDEN);

    painel_gaveta = lv_obj_create(tela);
    lv_obj_set_size(painel_gaveta, UI_LARG_GAVETA, 480);
    lv_obj_align(painel_gaveta, LV_ALIGN_TOP_LEFT, 0, 0);
    ui_estilo_cartao(painel_gaveta);
    lv_obj_set_style_radius(painel_gaveta, 0, 0);
    lv_obj_set_style_pad_all(painel_gaveta, 12, 0);
    lv_obj_add_flag(painel_gaveta, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t *tit = ui_rotulo(painel_gaveta, "MENU", &lv_font_montserrat_16, COR_TEXTO_FRACO);
    lv_obj_align(tit, LV_ALIGN_TOP_LEFT, 0, 0);

    lista = lv_obj_create(painel_gaveta);
    lv_obj_set_size(lista, UI_LARG_GAVETA - 24, 320);
    lv_obj_align(lista, LV_ALIGN_TOP_LEFT, 0, 28);
    lv_obj_set_style_bg_opa(lista, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(lista, 0, 0);
    lv_obj_set_style_pad_all(lista, 0, 0);
    lv_obj_set_style_pad_gap(lista, 8, 0);
    lv_obj_set_flex_flow(lista, LV_FLEX_FLOW_COLUMN);

    lv_obj_t *rod = ui_rotulo(painel_gaveta,
        "COL-TEST-01\nfw 0.1.0 - cfg v0\ntoque fora para fechar",
        &lv_font_montserrat_16, COR_TEXTO_FRACO);
    lv_obj_align(rod, LV_ALIGN_BOTTOM_LEFT, 0, 0);
}

void ui_gaveta_registrar_destino(const char *nome, const char *sufixo,
                                 lv_obj_t *tela_destino, int ativo) {
    if (n_destinos >= MAX_DESTINOS) return;
    destino_t *d = &destinos[n_destinos++];
    snprintf(d->nome, sizeof d->nome, "%s", nome);
    snprintf(d->sufixo, sizeof d->sufixo, "%s", sufixo ? sufixo : "");
    d->tela = tela_destino;
    d->ativo = ativo;

    lv_obj_t *item = lv_obj_create(lista);
    lv_obj_set_size(item, lv_pct(100), 44);
    ui_estilo_cartao(item);
    lv_obj_set_style_bg_color(item, lv_color_hex(0x242833), 0);
    if (!ativo) {
        /* Tracejado: anuncia o que vem sem prometer que abre. */
        lv_obj_set_style_border_color(item, lv_color_hex(COR_OFFLINE), 0);
    }
    lv_obj_add_flag(item, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(item, ao_tocar_destino, LV_EVENT_CLICKED, d);

    lv_obj_t *n = ui_rotulo(item, d->nome, &lv_font_montserrat_20,
                            ativo ? COR_TEXTO : COR_OFFLINE);
    lv_obj_align(n, LV_ALIGN_LEFT_MID, 0, 0);
    if (*d->sufixo) {
        lv_obj_t *s = ui_rotulo(item, d->sufixo, &lv_font_montserrat_16, COR_TEXTO_FRACO);
        lv_obj_align(s, LV_ALIGN_RIGHT_MID, 0, 0);
    }
}
```

- [ ] **Step 3: Ligar o puxador**

Em `ui.c`, no `montar_puxador`, tornar clicável:

```c
    lv_obj_add_flag(p, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(p, ao_tocar_puxador_ext, LV_EVENT_CLICKED, NULL);
```

com, acima:

```c
static void ao_tocar_puxador_ext(lv_event_t *ev) { (void)ev; ui_gaveta_abrir(); }
```

E em `montar_shell`, depois da coluna de alarmes:

```c
    ui_gaveta_criar(tela);
    ui_gaveta_registrar_destino("Diagnostico", "", NULL, 0);   /* Task 7 liga a tela */
    ui_gaveta_registrar_destino("Configuracao", "PIN", NULL, 0); /* Task 8 */
    ui_gaveta_registrar_destino("Historico", "futuro", NULL, 0);
    ui_gaveta_registrar_destino("Sobre", "futuro", NULL, 0);
```

- [ ] **Step 4: Compilar, gravar e confirmar com os olhos**

**Pedir ao Afonso:** tocar no puxador da esquerda abre a gaveta com os quatro itens; Histórico e Sobre aparecem apagados. Tocar fora fecha. Com a coluna de alarmes visível, abrir a gaveta e tocar num cartão de alarme não se confundem.

- [ ] **Step 5: Commit**

```bash
git add src/ui/ui_gaveta.c src/ui/ui.c src/ui/ui_interno.h
git commit -m "feat: left drawer with visible handle and menu destinations"
```

---

### Task 7: Tela de diagnóstico

Implementa a Task 14 step 2 do plano do firmware.

**Files:**
- Create: `src/ui/ui_diag.c`
- Modify: `src/ui/ui.h`, `src/ui/ui_interno.h`, `src/ui/ui.c`

**Interfaces:**
- Produces:
  - `void ui_diag_atualizar(uint8_t endereco, int respondendo, unsigned erros_crc, unsigned latencia_ms);`
  - `void ui_diag_atualizar_rede(const char *ssid, int rssi, int mqtt_ok, const char *motivo_mqtt, unsigned long sd_livre_kb, const char *ultimo_selado, int config_versao, const char *fonte_hora);`
  - `lv_obj_t *ui_diag_criar(lv_obj_t *tela);` *(interno — devolve a tela para registar na gaveta)*

- [ ] **Step 1: Escrever `src/ui/ui_diag.c`**

Tela cheia escondida por default, com botão `< Voltar` no topo que chama `ui_voltar_ao_dashboard()`. Duas partes:

**Tabela do barramento** (`lv_table`), uma linha por endereço, colunas: `Endereco`, `Estado`, `Erros CRC`, `Latencia`. `ui_diag_atualizar` escreve na linha do endereço.

**Bloco de rede**, rótulos em coluna: SSID e RSSI, estado do MQTT, SD livre, último arquivo selado, `config_version` aplicada, fonte da hora.

```c
/* O estado do MQTT distingue "sem rede" de "auth recusada" — requisito
 * explicito do design §5.2. O segundo e erro de cadastro no Odoo, o primeiro
 * e erro de campo, e confundi-los manda o tecnico para o lado errado. */
static void pintar_mqtt(int ok, const char *motivo) {
    if (ok) {
        lv_label_set_text(rot_mqtt_diag, "MQTT: conectado");
        lv_obj_set_style_text_color(rot_mqtt_diag, lv_color_hex(COR_OK), 0);
    } else {
        lv_label_set_text_fmt(rot_mqtt_diag, "MQTT: %s",
                              motivo && *motivo ? motivo : "desconhecido");
        lv_obj_set_style_text_color(rot_mqtt_diag, lv_color_hex(COR_ALARME), 0);
    }
}
```

- [ ] **Step 2: Registar na gaveta**

Em `montar_shell`, substituir o destino inativo:

```c
    ui_gaveta_registrar_destino("Diagnostico", "", ui_diag_criar(tela), 1);
```

- [ ] **Step 3: O mock alimenta o diagnóstico**

Em `ui_mock.c`, no laço:

```c
        ui_diag_atualizar(1, 1, 0, 12);
        ui_diag_atualizar(2, 1, 3, 18);
        ui_diag_atualizar(3, 0, 47, 0);
        ui_diag_atualizar_rede("REDE-TESTE", -62, 1, "", 7 * 1024 * 1024,
                               "2026-07-27_HUB-A-COL-A_leituras.txt", 12, "NTP");
```

- [ ] **Step 4: Compilar, gravar e confirmar com os olhos**

**Pedir ao Afonso:** abrir a gaveta, tocar em Diagnóstico. A tabela mostra três endereços, o terceiro a vermelho com 47 erros de CRC. `< Voltar` regressa ao dashboard, e o carrossel continua a andar.

- [ ] **Step 5: Commit**

```bash
git add src/ui/ui_diag.c src/ui/ui.c src/ui/ui.h src/ui/ui_interno.h src/ui/ui_mock.c
git commit -m "feat: diagnostics screen with bus table and network block"
```

---

### Task 8: Tela de provisionamento com PIN e QR

Implementa a Task 14 step 4 do plano do firmware.

**Files:**
- Create: `src/ui/ui_config.c`
- Modify: `src/ui/ui_interno.h`, `src/ui/ui.c`

**Interfaces:**
- Produces:
  - `lv_obj_t *ui_config_criar(lv_obj_t *tela);` *(interno)*

- [ ] **Step 1: Escrever `src/ui/ui_config.c`**

Duas fases na mesma tela cheia:

**Fase PIN.** `lv_btnmatrix` de 4×3 com os dígitos, campo mascarado, PIN lido do NVS (namespace `"coletor"`, chave `"pin_ui"`), default `"0000"`. Aviso visível na tela quando o PIN ainda é o default:

```c
    lv_obj_t *aviso = ui_rotulo(tela_pin,
        "PIN de fabrica em uso - troque no Odoo",
        &lv_font_montserrat_16, COR_ATENCAO);
```

**Fase campos.** SSID, senha WiFi, host e porta do broker, `coletor_id`, utilizador e senha FTP, com `lv_textarea` e teclado `lv_keyboard`. Botão "Chave publica" mostra o fingerprint em fonte grande e um `lv_qrcode` com o PEM.

Aviso obrigatório na tela, do design §5.2:

```c
    ui_rotulo(painel, "A credencial FTP daqui e SOBRESCRITA pela config do Odoo.\n"
                      "Serve ao primeiro boot e a recuperacao em campo.",
              &lv_font_montserrat_16, COR_ATENCAO);
```

- [ ] **Step 2: Registar na gaveta**

```c
    ui_gaveta_registrar_destino("Configuracao", "PIN", ui_config_criar(tela), 1);
```

- [ ] **Step 3: Compilar, gravar e confirmar com os olhos**

**Pedir ao Afonso:** Configuração pede PIN; `0000` entra e mostra o aviso de PIN de fábrica; PIN errado recusa. Lá dentro, o teclado aparece ao tocar num campo e o QR é legível com o telemóvel.

- [ ] **Step 4: Commit**

```bash
git add src/ui/ui_config.c src/ui/ui.c src/ui/ui_interno.h
git commit -m "feat: provisioning screen with PIN gate, fields and pubkey QR"
```

---

### Task 9: Tela de detalhe com gráfico

Implementa a Task 14 step 1 do plano do firmware.

**Files:**
- Create: `src/ui/ui_detalhe.c`
- Modify: `src/ui/ui.h`, `src/ui/ui_interno.h`, `src/ui/ui_dashboard.c`

**Interfaces:**
- Consumes: `ui_sensor_t.hist` (Task 2).
- Produces:
  - `void ui_mostrar_detalhe(const char *sensor_id);`
  - `lv_obj_t *ui_detalhe_criar(lv_obj_t *tela);` *(interno)*

- [ ] **Step 1: Escrever `src/ui/ui_detalhe.c`**

`lv_chart` de linha com as últimas 60 leituras do buffer circular. O histórico está em décimos:

```c
/* hist guarda valor x10 para caber no int32 do lv_chart. O eixo Y usa a mesma
 * escala, e o rotulo divide por 10 na hora de escrever. */
static void carregar_serie(ui_sensor_t *s) {
    lv_chart_set_point_count(grafico, (uint32_t)s->n_hist);
    for (size_t k = 0; k < s->n_hist; k++) {
        size_t idx = (s->proximo_hist + UI_HIST - s->n_hist + k) % UI_HIST;
        lv_chart_set_value_by_id(grafico, serie, (uint32_t)k, s->hist[idx]);
    }
}
```

Duas linhas horizontais nos limites (`lv_chart_add_series` extra ou `lv_line` sobreposto), última actualização, estado do dispositivo Modbus, e botão `< Voltar`.

- [ ] **Step 2: Ligar o toque no tile**

Em `ui_dashboard.c`, substituir o stub:

```c
static void ao_tocar_tile(lv_event_t *ev) {
    ui_sensor_t *s = lv_event_get_user_data(ev);
    ui_mostrar_detalhe(s->sensor_id);
}
```

- [ ] **Step 3: Compilar, gravar e confirmar com os olhos**

**Pedir ao Afonso:** tocar num tile abre o detalhe com a curva a subir e descer, as linhas de limite visíveis, e `< Voltar` a regressar. Com a coluna de alarmes aberta, tocar num tile ainda abre o detalhe do sensor certo.

- [ ] **Step 4: Commit**

```bash
git add src/ui/ui_detalhe.c src/ui/ui_dashboard.c src/ui/ui.h src/ui/ui_interno.h
git commit -m "feat: sensor detail screen with 60-sample chart and limit lines"
```

---

### Task 10: Fonte de 96 px para a densidade 1

**Files:**
- Create: `src/ui/fonte_valor_96.c`
- Modify: `src/ui/ui_dashboard.c`

- [ ] **Step 1: Gerar a fonte**

O LVGL traz Montserrat até 48 px. A densidade 1 precisa de 96. Gerar **só os glifos usados** — o alfabeto inteiro a 96 px custaria dezenas de KB de flash sem uso:

```bash
npx lv_font_conv --font Montserrat-SemiBold.ttf --size 96 --bpp 4 --format lvgl \
  --symbols "0123456789.,-+ CFRHbarpsi%" --lv-font-name fonte_valor_96 \
  -o src/ui/fonte_valor_96.c
```

- [ ] **Step 2: Usar na densidade 1**

Em `ui_dashboard.c`:

```c
LV_FONT_DECLARE(fonte_valor_96);

static const lv_font_t *fonte_do_valor(int densidade) {
    switch (ui_calc_densidade_valida(densidade)) {
        case 1:  return &fonte_valor_96;
        case 6:  return &lv_font_montserrat_40;
        case 12: return &lv_font_montserrat_28;
        default: return &lv_font_montserrat_48;
    }
}
```

- [ ] **Step 3: Medir o custo em flash**

Comparar o `Flash:` do build antes e depois.
Expected: acréscimo abaixo de 40 KB. Se passar muito disso, reduzir o conjunto de símbolos ou baixar `--bpp` para 2.

- [ ] **Step 4: Confirmar com os olhos**

Pôr `ui_definir_densidade(1)`, gravar. **Pedir ao Afonso:** um único sensor, número gigante, legível do fundo da sala.

- [ ] **Step 5: Commit**

```bash
git add src/ui/fonte_valor_96.c src/ui/ui_dashboard.c
git commit -m "feat: 96px value font for single-sensor density"
```

---

### Task 11: Verificação completa e documentação

**Files:**
- Create: `docs/UI.md`
- Modify: `TODO.md`

- [ ] **Step 1: Roteiro do spec §10, ponto por ponto**

Com o Afonso à frente do painel, percorrer os sete pontos e registar o resultado de cada um:

1. 12 sensores, densidade 4 → 3 páginas, carrossel a rodar.
2. Um sensor fora de faixa → coluna aparece, grade reflui, carrossel salta e segura 15 s, depois volta a rodar com o alarme ainda na coluna.
3. Doze fora de faixa → esteira roda.
4. Toque → tudo congela; largar → retoma após 15 s.
5. Puxar a gaveta com a coluna cheia → sem disputa de gesto.
6. Densidade trocada em runtime → grade reconstrói sem reboot.
7. Sensor a `sensor_offline` → tile cinza mantendo o último valor.

Para o ponto 7, forçar no mock: a cada 30 s, mandar um sensor com `status = "sensor_offline"`.

- [ ] **Step 2: Medir o FPS com a esteira a andar**

Com 12 alarmes activos, medir o tempo de `lv_timer_handler` durante 30 s.
Expected: a UI não atrasa o `[coletor] vivo` de 1 s. Se atrasar, baixar `ui_esteira_px_s` e registar o novo default em `docs/UI.md`.

- [ ] **Step 3: Escrever `docs/UI.md`**

Registar: densidades e a que distância cada uma se lê; as chaves de config e os defaults **medidos** (não os palpites do spec); o resultado dos sete pontos com data; e o que ficou por fazer (modal, reconhecimento, histórico).

- [ ] **Step 4: Actualizar o `TODO.md`**

Mover para Feito com data ISO, referindo que T13 step 3 e T14 steps 1/2/4 ficaram cobertos e que T14 step 3 foi cancelada pelo spec.

- [ ] **Step 5: Commit**

```bash
git add docs/UI.md TODO.md
git commit -m "docs: UI verification results and measured defaults"
```

---

## Cobertura do spec

| Secção do spec | Task |
|---|---|
| §3 Geometria | 1, 2 |
| §3.1 Densidades e fontes | 3, 10 |
| §3.2 Conteúdo e estados do tile | 3 |
| §4 Paginação e carrossel | 3, 4 |
| §5 Coluna de alarmes e esteira | 5 |
| §6 Gaveta lateral | 6, 7, 8 |
| §7 Configuração | 3 (`ui_definir_densidade`), 4 (`ui_definir_ritmo`), 8 (PIN) |
| §8 Fora de escopo | — deliberadamente não implementado |
| §9 Interfaces | 1, 3, 4, 5 |
| §10 Verificação | 1 (host), 11 (hardware) |
| §11 Riscos | 10 (fonte), 11 (FPS da esteira) |

**Ligação à config real do Odoo** (`ui.densidade`, `ui.rotacao_s`, …) não está aqui: o agente de configuração é a Task 11 do plano do firmware. Este plano expõe `ui_definir_densidade` e `ui_definir_ritmo`, que é o que essa task vai chamar.
