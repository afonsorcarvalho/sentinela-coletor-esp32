# esp32-screen-dump — Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development ou superpowers:executing-plans.

**Goal:** Trazer o conteúdo do ecrã de um ESP32-S3 com painel RGB para o PC como PNG, para que a verificação de layout deixe de exigir uma pessoa à frente do painel.

**Architecture:** Componente ESP-IDF autónomo que lê o framebuffer do `esp_lcd` e o transmite em binário cru pelo USB Serial/JTAG, mais um script Python que recebe e converte. O componente **não conhece o projeto que o usa**: recebe o handle do painel e, opcionalmente, callbacks de lock. Nasce em `components/` deste projeto e sai para repositório próprio quando estiver provado.

**Tech Stack:** ESP-IDF 5.4.2, `esp_lcd`, `driver/usb_serial_jtag`, `esp_crc`. Lado do PC: Python 3 com `pyserial`, `numpy`, `Pillow`.

**Investigação de suporte:** todas as decisões abaixo vieram de leitura do código do IDF 5.4.2 e do LVGL 9.5.0 no disco. Os pontos que continuam por medir estão marcados.

---

## Decisões, com o porquê

| # | Decisão | Alternativa descartada |
|---|---|---|
| C1 | **Ler o framebuffer**, não `lv_snapshot_take` | O snapshot **re-renderiza** a árvore de objetos: não inclui `top layer` nem `sys layer`, portanto modais e dropdowns desaparecem da imagem. Mostraria o que *devia* estar no ecrã, não o que está. Além disso precisa de +768 KB e de ligar `LV_USE_SNAPSHOT` |
| C2 | **Sem invalidação de cache** antes de ler | Todas as operações de cache no `esp_lcd_panel_rgb.c` são `DIR_C2M` (writeback). Nada faz DMA *para dentro* do framebuffer — só o CPU lá escreve. A cache do CPU é a cópia mais fresca |
| C3 | **Binário cru, sem compressão nem base64** | A ~875 KB/s, 768 KB passam em ~1 s. Comprimir é trabalho no dispositivo para poupar tempo que sobra; base64 inflaciona 33% sem ganho. Comprime-se no PC, onde é grátis |
| C4 | **`usb_serial_jtag_write_bytes`**, não `printf` | O caminho VFS escreve **byte a byte** (mutex + ring buffer + RMW por carácter) — é daí que vem o folclore dos 200 KB/s. E descarta bytes ao fim de 50 ms sem o host ler |
| C5 | **Copiar para buffer em PSRAM sob lock, depois transmitir** | Transmitir direto do framebuffer durante ~1 s dá imagem incoerente: o relógio da barra muda a meio e o PNG sai com o topo de um instante e a base de outro |
| C6 | **v1 só para painéis RGB paralelos** | `esp_lcd_rgb_panel_get_frame_buffer` só existe para RGB. Painéis SPI/QSPI não têm framebuffer legível do lado do ESP32 — exigiriam o caminho do snapshot, com as limitações de C1 |
| C7 | **Componente primeiro, repositório depois** | Extrair para repo próprio antes de funcionar uma vez é generalizar às cegas |

---

## Estrutura

```
components/esp32_screen_dump/
  CMakeLists.txt
  idf_component.yml
  include/screen_dump.h
  screen_dump.c
  README.md
tools/
  snap.py                      # lado do PC
```

---

### Task C1: Componente e dump pelo serial

**Files:**
- Create: `components/esp32_screen_dump/CMakeLists.txt`
- Create: `components/esp32_screen_dump/include/screen_dump.h`
- Create: `components/esp32_screen_dump/screen_dump.c`

**Interfaces:**
- Produces:
  - `esp_err_t screen_dump_iniciar(const screen_dump_cfg_t *cfg);`
  - `esp_err_t screen_dump_capturar(void);`
  - `void screen_dump_servir(void);` — tarefa que escuta o comando e dispara

- [ ] **Step 1: `CMakeLists.txt`**

```cmake
idf_component_register(SRCS "screen_dump.c"
                       INCLUDE_DIRS "include"
                       REQUIRES esp_lcd driver esp_hw_support)
```

- [ ] **Step 2: `include/screen_dump.h`**

```c
/*
 * Captura o framebuffer de um painel RGB do esp_lcd e envia-o em binario cru
 * pelo USB Serial/JTAG.
 *
 * LIMITE: so painel RGB paralelo. Paineis SPI/QSPI nao tem framebuffer
 * legivel do lado do ESP32 — esp_lcd_rgb_panel_get_frame_buffer nao existe
 * para eles.
 *
 * O componente nao conhece quem o usa: recebe o handle do painel e, se
 * houver, callbacks para congelar a UI durante a copia.
 */
#pragma once

#include "esp_err.h"
#include "esp_lcd_panel_ops.h"

typedef struct {
    esp_lcd_panel_handle_t painel;
    uint16_t largura;
    uint16_t altura;
    /* Opcionais. Sem eles a copia sai de um ecra que pode mudar a meio. */
    void (*travar)(void *ctx);
    void (*destravar)(void *ctx);
    void *ctx;
} screen_dump_cfg_t;

esp_err_t screen_dump_iniciar(const screen_dump_cfg_t *cfg);

/* Copia o framebuffer e transmite. Bloqueia ate acabar (~1 s a 800x480). */
esp_err_t screen_dump_capturar(void);

/* Tarefa que escuta "SNAP\n" no serial e chama screen_dump_capturar(). */
void screen_dump_servir(void);
```

- [ ] **Step 3: `screen_dump.c`**

```c
#include "screen_dump.h"

#include <string.h>

#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include "esp_crc.h"
#include "esp_heap_caps.h"
#include "esp_lcd_panel_rgb.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "screen_dump";

static screen_dump_cfg_t cfg;
static uint8_t *copia;
static size_t total;

esp_err_t screen_dump_iniciar(const screen_dump_cfg_t *c) {
    if (!c || !c->painel || !c->largura || !c->altura) return ESP_ERR_INVALID_ARG;
    cfg = *c;
    total = (size_t)cfg.largura * cfg.altura * 2;

    /* Buffer proprio: transmitir direto do framebuffer durante ~1 s daria
     * imagem incoerente, porque a UI continua a desenhar por baixo. */
    copia = heap_caps_malloc(total, MALLOC_CAP_SPIRAM);
    if (!copia) return ESP_ERR_NO_MEM;

    usb_serial_jtag_driver_config_t u = USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
    u.tx_buffer_size = 16 * 1024;   /* o default sao 256 bytes */
    esp_err_t e = usb_serial_jtag_driver_install(&u);
    if (e != ESP_OK && e != ESP_ERR_INVALID_STATE) return e;
    usb_serial_jtag_vfs_use_driver();

    ESP_LOGI(TAG, "pronto: %ux%u, %u bytes por imagem",
             cfg.largura, cfg.altura, (unsigned)total);
    return ESP_OK;
}

esp_err_t screen_dump_capturar(void) {
    void *fb = NULL;
    esp_err_t e = esp_lcd_rgb_panel_get_frame_buffer(cfg.painel, 1, &fb);
    if (e != ESP_OK) return e;

    /* Sem invalidacao de cache: nada faz DMA para dentro do framebuffer, so
     * o CPU la escreve. Todos os msync do driver RGB sao C2M. */
    if (cfg.travar) cfg.travar(cfg.ctx);
    memcpy(copia, fb, total);
    if (cfg.destravar) cfg.destravar(cfg.ctx);

    printf("\nSNAP %u %u 16\n", cfg.largura, cfg.altura);
    fflush(stdout);

    size_t enviado = 0;
    while (enviado < total) {
        size_t n = total - enviado;
        if (n > 4096) n = 4096;
        /* Tudo-ou-nada: devolve 0 ou n, nunca parcial. Timeout finito —
         * com portMAX_DELAY ficamos presos se o host parar de drenar. */
        int w = usb_serial_jtag_write_bytes(copia + enviado, n, pdMS_TO_TICKS(1000));
        if (w <= 0) {
            ESP_LOGE(TAG, "host parou aos %u bytes", (unsigned)enviado);
            return ESP_ERR_TIMEOUT;
        }
        enviado += (size_t)w;
    }

    printf("\nSNAPEND %08x\n", (unsigned)esp_crc32_le(0, copia, total));
    fflush(stdout);
    return ESP_OK;
}

static void tarefa_servir(void *arg) {
    char linha[16];
    size_t n = 0;
    while (1) {
        uint8_t c;
        if (usb_serial_jtag_read_bytes(&c, 1, pdMS_TO_TICKS(500)) == 1) {
            if (c == '\n' || c == '\r') {
                linha[n] = 0;
                if (strcmp(linha, "SNAP") == 0) screen_dump_capturar();
                n = 0;
            } else if (n < sizeof linha - 1) {
                linha[n++] = (char)c;
            }
        }
    }
}

void screen_dump_servir(void) {
    xTaskCreate(tarefa_servir, "snap", 4096, NULL, 2, NULL);
}
```

- [ ] **Step 4: Commit**

```bash
git add components/esp32_screen_dump
git commit -m "feat: framebuffer capture component for RGB panels"
```

---

### Task C2: Receptor no PC e prova com o ecrã azul do boot

**Files:**
- Create: `tools/snap.py`

- [ ] **Step 1: `tools/snap.py`**

```python
"""Pede uma captura ao coletor e grava PNG.

Uso: python tools/snap.py [COM9] [saida.png]
"""
import sys
import zlib

import numpy as np
import serial
from PIL import Image

porta = sys.argv[1] if len(sys.argv) > 1 else "COM9"
saida = sys.argv[2] if len(sys.argv) > 2 else "screen.png"

with serial.Serial(porta, 115200, timeout=10) as s:  # baud e ignorado no CDC
    s.reset_input_buffer()
    s.write(b"SNAP\n")

    # Cabecalho: pode vir precedido de linhas de log.
    while True:
        linha = s.readline().decode("ascii", "replace").strip()
        if linha.startswith("SNAP "):
            _, larg, alt, bpp = linha.split()
            larg, alt = int(larg), int(alt)
            break
        if not linha:
            raise SystemExit("sem resposta — o firmware tem screen_dump_servir()?")

    total = larg * alt * 2
    bruto = s.read(total)
    if len(bruto) != total:
        raise SystemExit(f"recebido {len(bruto)} de {total} bytes")

    fim = s.readline().decode("ascii", "replace").strip()

crc_esperado = int(fim.split()[1], 16) if fim.startswith("SNAPEND") else None
crc = zlib.crc32(bruto) & 0xFFFFFFFF
if crc_esperado is not None and crc != crc_esperado:
    raise SystemExit(f"CRC nao bate: {crc:08x} != {crc_esperado:08x}")

# '<u2' e explicito: little-endian. Deixar o numpy adivinhar e receita para
# imagem trocada em maquina de outra arquitectura.
v = np.frombuffer(bruto, dtype="<u2").reshape(alt, larg)
r = ((v >> 11) & 0x1F).astype(np.uint8)
g = ((v >> 5) & 0x3F).astype(np.uint8)
b = (v & 0x1F).astype(np.uint8)

# Replicar os bits altos, nao multiplicar por 8/4: multiplicar nunca chega a
# 255 e o branco sairia cinzento.
r = (r << 3) | (r >> 2)
g = (g << 2) | (g >> 4)
b = (b << 3) | (b >> 2)

Image.fromarray(np.dstack([r, g, b])).save(saida)
print(f"{saida}: {larg}x{alt}, crc {crc:08x}")
```

- [ ] **Step 2: Instalar dependências**

```powershell
python -m pip install pyserial numpy pillow
```

- [ ] **Step 3: Commit**

```bash
git add tools/snap.py
git commit -m "feat: PC-side receiver converting raw RGB565 to PNG"
```

---

### Task C3: Ligar ao coletor e provar no hardware

**Files:**
- Modify: `src/ui/ui.c`, `src/ui/ui.h`, `src/app/main.c`

- [ ] **Step 1: Expor o handle do painel**

Em `src/ui/ui.h`:

```c
/* Para o componente de captura. Devolve NULL antes de ui_iniciar(). */
esp_lcd_panel_handle_t ui_painel(void);
```

Em `src/ui/ui.c`:

```c
esp_lcd_panel_handle_t ui_painel(void) { return painel; }

/* Adaptadores para o screen_dump: o componente nao conhece o nosso mutex. */
void ui_travar_para_captura(void *ctx) { (void)ctx; ui_lock(); }
void ui_destravar_para_captura(void *ctx) { (void)ctx; ui_unlock(); }
```

- [ ] **Step 2: Arrancar no `main.c`**

```c
    screen_dump_cfg_t sd = {
        .painel = ui_painel(),
        .largura = 800,
        .altura = 480,
        .travar = ui_travar_para_captura,
        .destravar = ui_destravar_para_captura,
    };
    ESP_ERROR_CHECK(screen_dump_iniciar(&sd));
    screen_dump_servir();
```

- [ ] **Step 3: Teste de sanidade da ordem dos bytes**

Antes de olhar para a UI, provar as cores com algo cuja resposta já se sabe. O `ui_iniciar` pinta o ecrã de **azul sólido** (`pintar(0x001F)`) antes do LVGL arrancar.

Capturar logo após o boot, com o LVGL ainda por desenhar, e abrir o PNG.
Expected: **imagem azul**. Se sair **vermelha**, R e B estão trocados na conversão.

- [ ] **Step 4: Capturar a UI real**

```powershell
python tools/snap.py COM9 docs/capturas/dashboard.png
```

Expected: o dashboard, com os tiles e a barra. Comparar com o que o Afonso vê.

- [ ] **Step 5: Medir o tempo real**

Cronometrar. Expected: 1 a 3 s. Se passar muito disso, o suspeito é o buffer de leitura do lado do PC, não o dispositivo.

- [ ] **Step 6: Commit**

```bash
git add src/ui/ui.c src/ui/ui.h src/app/main.c docs/capturas
git commit -m "feat: wire screen capture into the collector firmware"
```

---

### Task C4: Extrair para repositório próprio

Só depois de C3 estar provado no hardware.

- [ ] **Step 1: README do componente**

Cobrir: o que faz, o limite de painéis RGB (C6), a API, o `snap.py`, e o aviso de que o `baud` é ignorado no USB Serial/JTAG nativo.

- [ ] **Step 2: `idf_component.yml`**

```yaml
version: "0.1.0"
description: Capture an esp_lcd RGB panel framebuffer and stream it over USB Serial/JTAG
url: https://github.com/afonsorcarvalho/esp32-screen-dump
dependencies:
  idf:
    version: ">=5.0"
```

- [ ] **Step 3: Criar o repositório**

**Público**, `afonsorcarvalho/esp32-screen-dump`. Pedir confirmação ao Afonso antes de criar — é acção para fora.

- [ ] **Step 4: Voltar como submódulo**

```bash
git rm -r --cached components/esp32_screen_dump
git submodule add https://github.com/afonsorcarvalho/esp32-screen-dump components/esp32_screen_dump
```

---

## O que isto não faz

- **Não testa interação.** Captura estado. Toque, gestos e transições do tileview continuam a exigir uma pessoa.
- **Não substitui olhos na revisão fina.** Um modelo de visão apanha sobreposição, texto cortado, cor errada e tile em falta; é pouco fiável em alinhamento de 1–2 px.
- **Não vê o painel.** Captura o framebuffer, ou seja, o que o software mandou desenhar. Um defeito de timing do RGB, imagem rasgada no vidro ou cor errada por má ligação **não aparecem** — o buffer estaria perfeito.

## Por medir

- **Débito real em Windows.** A medição de ~875 KB/s que sustenta o C3 é de macOS. Em `usbser.sys` pode ser bastante pior. É o primeiro número a confirmar na C3 step 5.

---

# Parte 2 — Injecção de toque sintético

**Goal:** mandar `TAP`, `LONG` e `DRAG` pelo serial e exercitar a UI sem dedos.

**Architecture:** um **segundo** `lv_indev_t` do tipo POINTER, com `read_cb` próprio que
drena uma fila FreeRTOS **uma amostra por chamada**. O indev do GT911 fica intacto: cada
`lv_indev_t` tem a sua própria máquina de estados, portanto o real e o sintético não se
atrapalham. Os comandos entram no dispatcher que já existe no `screen_dump.c` — só pode
haver **um** leitor do USB Serial/JTAG.

## Números apurados no código do LVGL 9.5 (não na documentação)

Todos hardcoded em `src/indev/lv_indev.c` e atribuídos em `lv_indev_create()`. **Não
passam pelo `lv_conf.h`** — procurá-los lá é perder tempo.

| Facto | Valor | Consequência |
|---|---|---|
| Período do timer de leitura | **33 ms** (`LV_DEF_REFR_PERIOD`) | é a cadência das amostras, não os 5 ms da `tarefa_lvgl` |
| `scroll_limit` | **10 px** | um `TAP` que escorregue 11 px **deixa de emitir `CLICKED`** |
| `gesture_min_distance` | **50 px** | e cada amostra tem de mover ≥3 px, senão o acumulador reinicia |
| `long_press_time` | **400 ms** | `LONG` precisa de ~20 amostras |
| `scroll_throw` | **10 %** | a inércia prevista é ≈ 10× a velocidade final |
| Decaimento da inércia | zero para `t >= 99 ms` | **é isto que torna o `DRAG` determinístico** |

**A regra que decide entre fiável e falsos negativos:** parar no destino e manter PRESSED
**≥200 ms** (6 amostras) antes de largar. Todas as entradas do histórico de velocidade
passam a decair para zero, e o encaixe do tileview fica **puramente posicional** — a
página mais próxima de onde se parou. Sem isto, o resultado depende da velocidade.

**Percurso mínimo para mudar de página:** metade da largura da página. **392 px** sem
coluna de alarmes, **312 px** com ela. Pedir 500 px; o recorte do `scroll_area` impede o
excesso, e `LV_OBJ_FLAG_SCROLL_ONE` no tileview torna impossível saltar duas páginas.

**Gestos não disparam dentro do tileview** — `indev_gesture()` desiste se houver
`scroll_obj`. Só servem em zonas não-scrolláveis, como o puxador de 16 px.

## Três armadilhas que custam horas se forem descobertas por tentativa

1. **Drenar a fila toda de uma vez faz o LVGL ver um salto, não um arrasto.** `vect` é o
   delta entre leituras consecutivas, e `last_point` só avança no fim de cada
   `indev_pointer_proc`. Uma amostra por chamada. **Não** usar `continue_reading`: dá a
   todas as amostras o mesmo `lv_tick_get()` e infla a inércia.
2. **O caminho sintético tem de chamar `ui_marcar_toque()`.** O `ler_toque` do GT911
   chama-o; se o sintético não chamar, o carrossel não congela durante o arrasto e a
   página muda debaixo do gesto — o teste falha por um motivo que não é o testado.
3. **Recortar as coordenadas ao ecrã é obrigatório.** Fora dos limites o LVGL faz
   `LV_LOG_WARN`, que com `LV_LOG_PRINTF 1` é um `printf` directo que o filtro de logs da
   captura **não** intercepta — cairia no meio dos 768 000 bytes de uma imagem.

## Bug latente a corrigir de caminho

`char linha[16]` em `screen_dump.c`. `DRAG 700 300 100 300` são 20 caracteres, e o
dispatcher descarta o excesso em silêncio. Crescer para 64.

## Protocolo

```
TAP  <x> <y>                    2 PRESSED + 2 RELEASED
LONG <x> <y>                    20 PRESSED + 2 RELEASED (>400 ms)
DRAG <x0> <y0> <x1> <y1> [ms]   1 + N interpoladas + 6 paradas + 2 RELEASED
RESET                           lv_indev_reset + esvazia a fila
```

A expansão em amostras faz-se **no firmware**, que conhece o período real do timer. `OK`
só é devolvido quando a fila esvazia, para a captura seguinte já apanhar o efeito.

## Verificação

A primeira sequência contra a placa: `SNAP` → `DRAG 700 300 200 300` → `SNAP`. O rodapé
tem de passar de `1/3` para `2/3`. Se não passar, o primeiro suspeito é o percurso ser
menor que metade da largura da página.

## O que isto NÃO testa

O GT911, o I2C, a calibração e o vidro ficam inteiramente por exercitar. Se o
digitalizador estiver espelhado em X, a injecção passa em todos os testes e o painel
continua avariado. **A verificação de espelhamento no `TODO.md` não fica resolvida por
isto** — precisa de um dedo real, uma vez.
