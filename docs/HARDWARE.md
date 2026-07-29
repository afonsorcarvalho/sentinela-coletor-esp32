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
- Driver do painel: **ST7262** (datasheet na seção *Resources* da wiki).

### 2.1 Timings — CONFIRMADOS

**Fonte:** demo oficial ESP-IDF da Waveshare,
`ESP32-S3-Touch-LCD-4.3B-BOX-Demo/ESP-IDF/08_lvgl_Porting/main/waveshare_rgb_lcd_port.c`,
linhas 78–135 (struct `esp_lcd_rgb_panel_config_t`) e
`.../main/waveshare_rgb_lcd_port.h`, linhas 33–68.
Download: <https://files.waveshare.com/wiki/ESP32-S3-Touch-LCD-4.3B/ESP32-S3-Touch-LCD-4.3B-BOX-Demo.zip>
(link na seção *Resources* da wiki).

| Parâmetro | Valor | Onde |
|---|---|---|
| `pclk_hz` | **16 MHz** | `waveshare_rgb_lcd_port.h:36` (ramo `#else`, 800×480) |
| `h_res` / `v_res` | 800 / 480 | `lvgl_port.h:31-32` |
| `hsync_pulse_width` | **4** | `waveshare_rgb_lcd_port.c:92` |
| `hsync_back_porch` | **8** | `waveshare_rgb_lcd_port.c:93` |
| `hsync_front_porch` | **8** | `waveshare_rgb_lcd_port.c:94` |
| `vsync_pulse_width` | **4** | `waveshare_rgb_lcd_port.c:95` |
| `vsync_back_porch` | **8** | `waveshare_rgb_lcd_port.c:96` |
| `vsync_front_porch` | **8** | `waveshare_rgb_lcd_port.c:97` |
| `flags.pclk_active_neg` | **1** (dados válidos na borda de descida) | `waveshare_rgb_lcd_port.c:100` |
| `data_width` / `bits_per_pixel` | 16 / 16 | `waveshare_rgb_lcd_port.h:40-41` |
| `disp_gpio_num` | **-1** (não há GPIO de DISP) | `waveshare_rgb_lcd_port.h:43` |
| `flags.fb_in_psram` | 1 | `waveshare_rgb_lcd_port.c:133` |
| bounce buffer | `h_res × 10` px (2× 16 KB em SRAM interna) | `waveshare_rgb_lcd_port.h:42` + `Kconfig.projbuild:6` |

> **Os 21 MHz da wiki são do modelo 1024×600, não deste.** O `#if ESP_PANEL_USE_1024_600_LCD`
> em `waveshare_rgb_lcd_port.h:33-37` usa 21 MHz só nesse ramo; o 800×480 usa 16 MHz.
> O benchmark LVGL de 26/41 fps citado na wiki foi medido no painel de 21 MHz.

**Ordem das linhas de dados** (`data_gpio_nums[0..15]`, `waveshare_rgb_lcd_port.h:48-63`):
`14, 38, 18, 17, 10, 39, 0, 45, 48, 47, 21, 1, 2, 42, 41, 40`
— ou seja B3..B7, G2..G7, R3..R7. Bate com a tabela acima.

- Backlight/`DISP`: **não é GPIO** — é `EXIO2` do expansor CH422G.
- `LCD_RST`: é **`EXIO3`** do CH422G — confirmado, ver §5.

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
varredura publicada na wiki mostra **`0x5D`** ocupado.

**Como o endereço é escolhido** (confirmado em `waveshare_rgb_lcd_port.c:40-69`):
o GT911 lê o nível do pino **INT** na subida do **RST**. O demo põe GPIO4 como
**saída em nível 0** antes de soltar `TP_RST` (EXIO1) → endereço **`0x5D`**.
Se GPIO4 estiver alto nesse instante o chip responde em `0x14`.
Consequência: GPIO4 só pode virar entrada de interrupção **depois** do reset —
o demo nem faz isso, lê o touch por polling (`int_gpio_num = -1`,
`waveshare_rgb_lcd_port.c:163`).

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

**Fonte:** `ESP32-S3-Touch-LCD-4.3B-BOX-Demo/ESP-IDF/05_IO_Test/lib/CH422G/CH422G.h`,
linhas 60–68 (mapa dos IO) e 41–58 (protocolo). Mesmo zip da §2.1.

| Pino | Máscara | Função | Fonte |
|---|---|---|---|
| EXIO0 | `0x01` | DI0 — entrada digital isolada 0 | `CH422G.h:60` |
| EXIO1 | `0x02` | TP_RST — reset do touch | `CH422G.h:61` |
| EXIO2 | `0x04` | DISP — enable do backlight do LCD | `CH422G.h:62` |
| EXIO3 | `0x08` | **LCD_RST — reset do painel** (confirmado) | `CH422G.h:63` |
| EXIO4 | `0x10` | **SD_CS** — chip select do TF, **ativo em nível baixo** | `CH422G.h:64` |
| EXIO5 | `0x20` | DI1 — entrada digital isolada 1 | `CH422G.h:65` |
| EXIO6/7 | `0x40`/`0x80` | sem função na placa | `CH422G.h:66-67` |
| OD0 / OD1 | — | DO0 / DO1 — saídas digitais isoladas (comando `0x23`) | `CH422G.h:52-56` |

**`USB_SEL` não existe no 4.3B.** O texto da wiki que o cita é do demo Arduino
do modelo **4.3** (sem "B"); o `CH422G.h` do 4.3B não tem esse pino.

### 5.1 Protocolo do CH422G — não tem registrador

O chip **não usa endereço de escravo + registrador**: o endereço I2C **é** o comando
(`CH422G.h:31-38`). Cada operação é uma escrita de 1 byte para o "endereço" certo:

| "Endereço" | Operação | Byte de dados |
|---|---|---|
| `0x24` | modo | `0x01` IO_OE (IO0..7 como saída), `0x02` A_SCAN, `0x04` OD_EN, `0x08` SLEEP |
| `0x38` | escreve saídas IO0..IO7 | bitmap das máscaras acima |
| `0x26` | lê estado dos IO | (leitura) |
| `0x23` | escreve saídas OC0..OC3 | `0x01`..`0x08` |

### 5.2 DO0/DO1 — o que ficou apurado na bancada (2026-07-29)

Duas dúvidas que a documentação da Waveshare não resolvia, respondidas ligando
um buzzer activo ao DO0:

- **O `OD_EN` (`0x24 <- 0x04`) NÃO é preciso.** O comando `0x23` aciona as saídas
  com o byte de modo que o bring-up já escreve (`0x24 <- 0x01`, só o `IO_OE`).
  A existência de um bit chamado OD_EN sugeria o contrário; não sugere.
  **Não** foi preciso mexer na sequência de arranque do painel.
- **A saída é open-drain e a lógica fica invertida** para uma carga ligada
  directamente a ela: escrever **0** puxa a saída a baixo e a carga **actua**;
  escrever **1** solta-a e a carga **desliga**. O sintoma de se enganar nisto é
  característico — o buzzer zumbe em contínuo e faz "três bipes de silêncio"
  onde devia fazer três bipes.

Quem ligar um relé ou um LED ao DO1 encontra a mesma inversão. O
`ui_saida_isolada(indice, ligado)` mantém o sentido natural ("saída accionada");
a inversão vive em quem conhece a carga, hoje o `src/aviso/buzzer.c`.

**Armadilha:** `0x24 <- 0x01` põe **os oito** IO em saída de uma vez. Com isso o
firmware passa a *acionar* DI0/DI1 em vez de os ler. O demo da Waveshare faz
exatamente isso para subir o LCD. Quando a Task de IO isolado precisar ler DI0/DI1,
tem de alternar o modo — e o LCD_RST/backlight ficam em aberto durante essa janela.

**Sequência de bring-up usada pela Waveshare** (`waveshare_rgb_lcd_port.c:55-69, 193-216`):
`0x24 <- 0x01`; `0x38 <- 0x2C` (TP_RST baixo); 100 ms; `0x38 <- 0x2E` (TP_RST alto);
200 ms; e no fim `0x38 <- 0x1E` para ligar o backlight (`0x1A` desliga).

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
- **COM O BARRAMENTO LIGADO NÃO SE GRAVA PELA USB — CONFIRMADO por medição**
  (2026-07-28, Task 9). Com o N4AIB16 ligado em A/B, cinco tentativas seguidas de
  `esptool` falharam, sempre do lado da **escrita** (`Write timeout`,
  `Serial data stream stopped`, e o erro 31 do Windows *"um dispositivo conectado ao
  sistema não está funcionando"*), enquanto a **leitura** da consola continuava a
  funcionar. Não é `esptool` nem contenção de porta: verificou-se que a placa estava
  em modo de descarga e que nenhum processo tinha a porta aberta. Desligar os dois
  fios A/B e repetir gravou **à primeira**, sem mais nenhuma alteração.
  Procedimento obrigatório em bancada: **desligar A/B → gravar → religar A/B**.
  O ciclo de leitura pergunta de segundo a segundo, portanto não é preciso reset
  depois de religar.
  **Causa provável, não confirmada:** o cabo USB da bancada tem 3 m. Um cabo
  marginal aguenta enquanto nada mais perturba a linha, e as correntes de terra
  que o 485 acrescenta empurram-no para lá do limite — o que explica o carácter
  intermitente (numa tentativa chegou a ler o MAC do chip antes de falhar). Um GND
  comum entre módulo e placa melhorou o handshake mas não resolveu. **Testar com um
  cabo USB curto antes de culpar a placa.**
- **Cartão SD validado** (2026-07-28): montado a **20 MHz à primeira** (SE32G, 30436 MB,
  CSD ver=2). MOSI=11, SCK=12, MISO=13, e o **CS é o EXIO4 do CH422G, não um GPIO** —
  o `sdspi` do IDF só sabe mexer em GPIOs, por isso a transacção é embrulhada pelo
  `host.do_transaction` (`src/armazenamento/sd.c`). O CS tem de passar pelo dono do
  expansor (`ui_exio_sd_cs`): o mesmo byte carrega DISP, LCD_RST e TP_RST, e um segundo
  shadow apagaria o ecrã no primeiro comando de SD.
- **A partição de fábrica default (1 MiB) não chega.** Assim que o FatFs entrou, a
  aplicação passou a 1 050 448 bytes e a placa entrou em ciclo de reinício com
  `No bootable app partitions`. Resolvido com `partitions.csv` (factory de 4 MB em
  `0x20000`, nvs de 64 KB). **A aplicação passou a ser gravada em `0x20000`, não em
  `0x10000`** — gravar só a app no offset antigo deixa a placa em boot loop.
- **Leitura real validada** (2026-07-28): N4AIB16 no endereço 1, 9600 8N1, FC04,
  base `0x0000`, 16 registos. Resposta de 37 bytes, `01 04 20 …`. Conferido à mão
  do hex ao vidro: `0x05CB` = 1483 → 14,83 mA → 74,15 °C num map 0–20 mA → 0…100 °C.
  Captura em `docs/capturas/t9-leitura-real-n4aib16.png`.
- **Não há eco — CONFIRMADO por medição** (2026-07-28, Task 9). Transceptores de
  direção automática costumam devolver no RX o frame que a própria placa acabou de
  transmitir, e isso obrigaria a descartá-lo antes de procurar a resposta. Aqui não
  acontece: com o barramento mudo, `uart_read_bytes` devolveu `lidos=0` em todas as
  tentativas (instrumento em `src/medicao/leitor.c`, ligável com
  `esp_log_level_set("leitor", ESP_LOG_DEBUG)`). Se numa revisão futura da placa
  `lidos` vier 8 com os bytes do próprio pedido, o eco voltou.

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

1. Chip transceptor do RS-485 e se o barramento é isolado — ler esquemático.
2. Deriva do PCF85063 — ler datasheet.

Resolvidas na Task 13: timings do painel RGB (§2.1) e `LCD_RST` = EXIO3 (§5).
`USB_SEL` não existe nesta placa (§5).
