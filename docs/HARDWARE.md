# HARDWARE — ESP32-S3-Touch-LCD-4.3B (Waveshare)

Levantamento da Task 0, Step 1 do plano. Todo fato aqui vem da wiki oficial;
o que a wiki não afirma está marcado `NÃO CONFIRMADO`.

**Fonte primária:** <https://www.waveshare.com/wiki/ESP32-S3-Touch-LCD-4.3B>
(consultada em 2026-07-27)
**Esquemático:** link "ESP32-S3-Touch-LCD-4.3B Schematic" na seção *Resources* da mesma wiki.
**Datasheets citados pela wiki:** GT911, CH422G, PCF85063.

> Atenção: existe também o modelo **4.3** (sem "B"). Este documento é do **4.3B**
> (versão industrial: RS485 + CAN + IO isolado + RTC + bateria). Pinagem difere.

---

## 1. Módulo, memória, alimentação

| Item | Valor | Fonte |
|---|---|---|
| Módulo | ESP32-S3-WROOM-1-**N16R8** | wiki §Onboard Resources |
| CPU | Xtensa LX7 dual-core, até 240 MHz | wiki §Specifications |
| Flash | **16 MB**, modo QIO, 120 MHz | wiki §Specifications + §Precautions (`CONFIG_ESPTOOLPY_FLASHMODE_QIO`, `FLASHFREQ_120M`) |
| PSRAM | **8 MB octal** (`CONFIG_SPIRAM_MODE_OCT=y`), 120 MHz | wiki §Precautions |
| SRAM interna / ROM | 512 KB / 384 KB | wiki §Features |
| Alimentação | USB-C 5 V **ou** DC 7–36 V | wiki §Specifications |
| Bateria | Li-ion 3.7 V MX1.25, carga por CS8501 (580 mA, ajustável em R45) | wiki §Onboard Resources |
| Consumo | 5 V / 450 mA | wiki §Specifications |
| Temperatura de operação | 0 °C ~ 65 °C | wiki §Specifications |

**Implicação para o coletor:** a faixa 0–65 °C é do produto, não do grau industrial.
Instalação em câmara fria (RDC 15) precisa do coletor **fora** da câmara, ou de
qualificação térmica própria. Registrar como risco de projeto.

---

## 2. Painel RGB 800×480

| Sinal | GPIO | Sinal | GPIO | Sinal | GPIO |
|---|---|---|---|---|---|
| VSYNC | 3 | HSYNC | 46 | DE | 5 |
| PCLK | 7 | | | | |
| R3 | 1 | G2 | 39 | B3 | 14 |
| R4 | 2 | G3 | 0 | B4 | 38 |
| R5 | 42 | G4 | 45 | B5 | 18 |
| R6 | 41 | G5 | 48 | B6 | 17 |
| R7 | 40 | G6 | 47 | B7 | 10 |
| | | G7 | 21 | | |

- Resolução **800×480**, IPS, 65K cores (RGB565: 5R+6G+5B = 16 linhas de dados).
- **PCLK 21 MHz** é o valor de referência da wiki (benchmark LVGL: 26 fps single-core,
  41 fps de interface). Demais parâmetros de timing (front/back porch, pulse width):
  **NÃO CONFIRMADO na wiki** — extrair do demo `08_DrawColorBar` / `09_lvgl_Porting`
  ou do `esp_lcd_panel_rgb` config do exemplo oficial.
- Backlight/`DISP`: **não é GPIO** — é `EXIO2` do expansor CH422G.
- `LCD_RST`: citado no texto dos demos, mas **sem número de EXIO na tabela**.
  NÃO CONFIRMADO — conferir no demo `05_IO_Test`.

GPIOs ocupados pelo painel: `0,1,2,3,5,7,10,14,17,18,21,38,39,40,41,42,45,46,47,48`.

---

## 3. Touch — GT911

| Sinal | Onde |
|---|---|
| TP_SDA | GPIO8 |
| TP_SCL | GPIO9 |
| TP_IRQ | GPIO4 |
| TP_RST | CH422G **EXIO1** |

Controlador **GT911** (capacitivo, 5 pontos, com interrupção). Endereço I2C: a
varredura publicada na wiki mostra **`0x5D`** ocupado (o GT911 usa 0x5D ou 0x14
conforme o nível do RST no boot).

---

## 4. I2C — barramento único compartilhado

**GPIO8 = SDA, GPIO9 = SCL.** Três periféricos no mesmo barramento:

| Dispositivo | Endereço | Papel |
|---|---|---|
| GT911 | `0x5D` | touch |
| PCF85063 | `0x51` | RTC |
| CH422G | `0x20`–`0x27` e `0x30`–`0x3F` | expansor de IO |

O CH422G ocupa **24 endereços** (a wiki avisa: "please do not use I2C devices with
the same address"). O conector I2C externo de 3.5 mm sai deste mesmo barramento —
qualquer periférico externo tem de evitar essa faixa.

---

## 5. Expansor CH422G — o que ele controla

| Pino | Função |
|---|---|
| EXIO0 | DI0 — entrada digital isolada 0 |
| EXIO1 | TP_RST — reset do touch |
| EXIO2 | DISP — enable do backlight do LCD |
| EXIO4 | **SD_CS** — chip select do cartão TF, **ativo em nível baixo** |
| EXIO5 | DI1 — entrada digital isolada 1 |
| OD0 / OD1 | DO0 / DO1 — saídas digitais isoladas |
| EXIO3 | NÃO CONFIRMADO (provável LCD_RST — verificar no `05_IO_Test`) |

---

## 6. Cartão microSD (TF) — **existe, e não conflita com o painel**

| Sinal | GPIO |
|---|---|
| MOSI | 11 |
| SCK | 12 |
| MISO | 13 |
| CS | CH422G **EXIO4** (ativo baixo) |

- Interface **SPI** (a wiki é explícita: *"The TF card uses SPI to communicate"*).
  Não é SDMMC — descartar 4-bit/alta taxa.
- **Nenhum dos pinos 11/12/13 aparece na tabela do painel RGB.** Sem conflito.
  → **A condição de parada da Task 0 do plano NÃO foi acionada. O plano segue.**
- **Quirk que muda o código:** o CS **não é um GPIO**. O driver SPI do IDF não pode
  assumir controle automático do CS — é preciso deixar `spics_io_num = -1` e baixar/
  levantar EXIO4 por I2C em volta de cada transação, ou manter CS baixo durante toda
  a sessão de uso do cartão (barramento SPI dedicado ao SD, sem outro escravo).
  Consequência: **cada transação SPI do SD carrega latência de I2C**. Isso pesa no
  `fsync` por linha (design §4, "Regra de ouro do módulo arquivo") — medir na Task 8.
- Cartão **industrial obrigatório** (design D10: SD é arquivo permanente).

---

## 7. RS-485 — direção automática

| Sinal | GPIO |
|---|---|
| RS485_RXD | 43 |
| RS485_TXD | 44 |

- Transceptor com **chaveamento automático TX/RX** (wiki: *"with automatic switching
  of the circuit's transmit and receive modes"*). **Não há pino DE/RE** para o firmware
  controlar → **não usar** `UART_MODE_RS485_HALF_DUPLEX` com RTS; usar UART normal.
- Chip transceptor específico: **NÃO CONFIRMADO na wiki** — ler no esquemático.
  Isolação: a wiki declara isolação óptica para o **IO digital**; para o RS485 diz só
  "Optocoupler isolation — isolate and protect the I/O pins on the board".
  **NÃO CONFIRMADO** se o barramento 485 em si é isolado. Verificar no esquemático
  antes de instalação em campo (relevante para surto e loop de terra).
- Resistor de terminação 120 Ω: **por switch físico na placa, desligado de fábrica**.
  Ligar só nas duas pontas do barramento.

**Armadilha crítica:** GPIO43/44 são os pinos **default de UART0** do ESP32-S3
(U0TXD=43, U0RXD=44) — e aqui estão **trocados** (43 = RXD do 485, 44 = TXD do 485).
Consequências para o firmware:

1. O console serial **não pode** sair por UART0 nesses pinos. Usar
   **USB Serial/JTAG** (`CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG=y`), que a placa já expõe
   pela USB-C (GPIO19/20).
2. O Modbus RTU usa **UART1** (ou UART2) remapeada por GPIO matrix para TX=44, RX=43.
3. Qualquer `printf` de debug que caia em UART0 vira lixo no barramento 485.
   Isso é um bug de campo silencioso — travar a config do console na Task 0.

---

## 8. CAN / TWAI

| Sinal | GPIO |
|---|---|
| CANTX | 15 |
| CANRX | 16 |

CAN 2.0. Não usado na v1 do coletor.

---

## 9. RTC — PCF85063

- Chip **PCF85063**, no I2C compartilhado (GPIO8/9), endereço **`0x51`**.
- Bateria de retenção: soquete **CR927**.
- Resolve o requisito de hora do design (§7, "Hora implausível"): há RTC com bateria,
  então SNTP é a fonte primária e o PCF85063 é o fallback local — não é preciso
  depender só de hora vinda do Pi por MQTT.
- Deriva do PCF85063 e necessidade de calibração periódica: **NÃO CONFIRMADO** —
  ler o datasheet (link na wiki) antes da Task 15.

---

## 10. USB

GPIO19 = USB_DN, GPIO20 = USB_DP. USB-C serve alimentação, gravação e console
(USB Serial/JTAG). Há `USB_SEL` controlado pelo CH422G segundo o texto do demo
`05_IO_Test`; número do EXIO **NÃO CONFIRMADO**.

---

## 11. UARTs livres

| UART | Situação |
|---|---|
| UART0 | pinos default (43/44) tomados pelo RS-485. Console deve migrar para USB Serial/JTAG |
| UART1 | **livre** → é a do Modbus RTU (remapear TX=44, RX=43) |
| UART2 | **livre**, mas sem pinos sobrando expostos (o painel come 20 GPIOs) |

GPIOs livres depois de painel + touch + SD + RS485 + CAN + USB: praticamente só
os que saem nos terminais de 3.5 mm (I2C externo) e o IO isolado via CH422G.
**Não há folga para um segundo barramento RS-485** — coerente com o design §11
(multi-barramento está fora da v1).

---

## 12. Consequências para o plano

| Fato apurado | Impacto |
|---|---|
| SD existe, SPI, sem conflito com painel | Task 0 **não** para. Tasks 8/12/17/18 seguem viáveis |
| SD_CS via CH422G (I2C) | Task 8: driver SPI com `spics_io_num = -1`; medir custo do fsync |
| RS485 nos pinos de UART0, trocados | Task 0/9: console em USB Serial/JTAG, Modbus em UART1 remapeada |
| Direção 485 automática | Task 9: UART normal, sem RTS/DE |
| RTC PCF85063 + CR927 | Task 15: fallback de hora local, sem depender do Pi |
| Flash 16 MB | Task 16: cabe partição com secure boot v2 e, no futuro, OTA A/B |
| PSRAM 8 MB octal @120 MHz | Framebuffer 800×480×2 = 750 KB; sobra folga para sparkline e LVGL |
| Faixa 0–65 °C | Risco: coletor não pode ficar dentro de câmara fria |

## 13. Pendências (`NÃO CONFIRMADO`)

1. Timings completos do painel RGB (porches, pulse width) — extrair do demo oficial.
2. EXIO de `LCD_RST` e de `USB_SEL`.
3. Chip transceptor do RS-485 e se o barramento é isolado — ler esquemático.
4. Deriva do PCF85063 — ler datasheet.
