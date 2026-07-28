# TODO — Firmware Coletor ESP32-S3-Touch-LCD-4.3B

Plano completo: [docs_sentinela/3-PLANO-IMPLEMENTACAO.md](docs_sentinela/3-PLANO-IMPLEMENTACAO.md)
Design: [docs_sentinela/2-DESIGN.md](docs_sentinela/2-DESIGN.md) · Handoff: [docs_sentinela/1-HANDOFF-LEIA-PRIMEIRO.md](docs_sentinela/1-HANDOFF-LEIA-PRIMEIRO.md)

## Em curso

- (nada)

## Pendente

### Host / native (sem hardware)
- [ ] T1 — SHA-256, base64, cabeçalho canônico + seed da cadeia
- [ ] T2 — `fmt_num` + linha de leitura
- [ ] T3 — Linha de alarme + rodapé
- [ ] T4 — Detector de alarme (histerese N=3)
- [ ] T5 — Escala, calibração, filtro EWMA
- [ ] T6 — Modbus RTU (CRC16, frames) + decode N4AIB16

### Alvo (ESP32)
- [ ] T7 — Assinador ECDSA P-256, chave em NVS
- [ ] T8 — Arquivo diário no SD (FatFS, `.parcial`, reparo de cauda, selagem)
- [ ] T9 — Leitura real do barramento RS-485
- [ ] T10 — Cliente MQTT (telemetria, alarme, status retido + LWT)
- [ ] T11 — Agente de configuração (config retida → NVS)
- [ ] T12 — Servidor FTP read-only
- [ ] T13 step 3 — UI: dashboard de tiles (bloqueado: precisa de `leitura_t` da T9 e do estado de MQTT da T10)
- [ ] T14 — UI: detalhe, diagnóstico, alarme, provisionamento
- [ ] T15 — Loop principal, rollover, watchdog
- [ ] T16 — Flash encryption + secure boot v2
- [ ] T17 — Validação E2E contra `ingestao/validador.py` (**critério de aceitação**)
- [ ] T18 — Rotação do SD + confirmação de download (`sentinela/coletado/...`)

### Fora deste plano
- [ ] Lado Python (repo `odoo_sentinela`): `hub/coletores_externos.py`, `enviador_sftp` por coletor, `api/config_publisher.py` por coletor, campos FTP em `sensor_monitor.coletor`
- [ ] Decidir tratamento do "parcial órfão" (design §10) — não bloqueia firmware

## Feito

- 2026-07-28 — **UI Task 2** — shell do dashboard ([plano](docs/superpowers/plans/2026-07-28-ui-coletor-dashboard.md)).
  Barra superior (WiFi/MQTT/SD + hora), rodapé com `coletor_id`, coluna do puxador
  de 16 px e camada de conteúdo vazia (`ui_camada_conteudo`). Repôs a compilação:
  o shell antigo chamava quatro funções que nunca existiram. `ui_dashboard.c`
  apagado — a Task 3 reescreve-o contra o spec novo. Build SUCCESS, gravado,
  `shell pronto` + `[coletor] vivo` na série. Falta a confirmação visual do Afonso.

- 2026-07-28 — **UI Task 1** — geometria pura (`src/ui/ui_calc.*`) com testes de host.

- 2026-07-27 — **T13 steps 1 e 2** (bring-up do painel + LVGL). Painel RGB 800×480
  a 16 MHz com framebuffer na PSRAM, touch GT911 em `0x5D`, LVGL 9.2 com
  `lv_timer_handler` a 5 ms e label "Sentinela" centrado. Timings e mapa dos EXIO
  do CH422G apurados no demo oficial da Waveshare e registados em
  [docs/HARDWARE.md](docs/HARDWARE.md) §2.1 e §5 — pendências 1 e 2 fechadas.
  **Confirmado no hardware pelo Afonso:** fundo azul e label "Sentinela" centrado
  visíveis no ecrã; toque a responder, com um arrasto capturado na série
  (`x=137→717` monotónico enquanto `y=173→99`). Eixos não trocados — x passa de 480,
  y nunca passa. Espelhamento não verificado: exigiria tocar num canto conhecido,
  e é irrelevante porque o hit-testing fica com o LVGL.
  LVGL e `esp_lcd_touch_gt911` entram por `src/idf_component.yml`, não por
  `lib_deps` — ver [docs/BUILD.md](docs/BUILD.md).

- 2026-07-27 — **T0 Bootstrap**. `pio test -e native` PASS (1 teste); `pio run -e coletor` SUCCESS;
  upload + `[coletor] vivo` confirmado na placa, com `esp_psram: SPI SRAM memory test OK`.
  Levantamento em [docs/HARDWARE.md](docs/HARDWARE.md): microSD é SPI (GPIO11/12/13, CS via
  CH422G EXIO4), **sem conflito com o painel RGB** → condição de parada do plano não acionada.
  Duas armadilhas de ambiente resolvidas e registadas em [docs/BUILD.md](docs/BUILD.md):
  build não pode correr no Git Bash (MSYS quebra o `idf_tools.py` em silêncio) e `click` teve
  de ser fixado em 8.1.8 (8.2+ quebra o esptool).
