# TODO — Firmware Coletor ESP32-S3-Touch-LCD-4.3B

Plano completo: [docs_sentinela/3-PLANO-IMPLEMENTACAO.md](docs_sentinela/3-PLANO-IMPLEMENTACAO.md)
Design: [docs_sentinela/2-DESIGN.md](docs_sentinela/2-DESIGN.md) · Handoff: [docs_sentinela/1-HANDOFF-LEIA-PRIMEIRO.md](docs_sentinela/1-HANDOFF-LEIA-PRIMEIRO.md)

## Em curso

- (nada)

## Pendente

### Divida conhecida da UI
- [ ] **Direccao da violacao tem duas fontes.** O tile deduz `ACIMA`/`ABAIXO` dos limites
  (`ui_dashboard.c`), enquanto o cartao da coluna usa a string que o chamador passou
  (`ui_alarme_mostrar`). Apanhado na captura `t5-esteira-1.png`, onde os dois discordam.
  Ali era artefacto do teste (alarmes forcados com valores dentro da faixa), mas com o
  detector real da T4 do plano do firmware passam a poder discordar a serio. Unificar
  quando o detector existir — e ele quem sabe a direccao.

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

### Infra (apanhado na UI Task 3)
- [ ] **PSRAM a 40 MHz não tem folga para o painel RGB.** `CONFIG_SPIRAM_SPEED_40M`
  com `fb_in_psram` + `bounce_buffer_size_px` deixa o ISR de refill a copiar
  ~30 MB/s da PSRAM em contexto de interrupção; qualquer carga de desenho séria
  aproxima o interrupt watchdog (300 ms). Avaliar `CONFIG_SPIRAM_SPEED_80M` em
  `sdkconfig.defaults` (é o que o demo da Waveshare usa).
- [ ] **`scripts/corrige_flag_map.py` não pega.** Com `framework = espidf` a flag
  `-Wl,-Map` não vem dos `LINKFLAGS` do SCons: é injectada por
  `espidf.py:1856` em `-DCMAKE_EXE_LINKER_FLAGS` e fica gravada no
  `CMakeCache.txt`/`build.ninja`. Um `extra_scripts` de SCons não lhe toca.

### Fora deste plano
- [ ] Lado Python (repo `odoo_sentinela`): `hub/coletores_externos.py`, `enviador_sftp` por coletor, `api/config_publisher.py` por coletor, campos FTP em `sensor_monitor.coletor`
- [ ] Decidir tratamento do "parcial órfão" (design §10) — não bloqueia firmware

## Feito

- 2026-07-28 — **UI Task 6** — gaveta lateral esquerda ([plano](docs/superpowers/plans/2026-07-28-ui-coletor-dashboard.md)).
  `ui_gaveta.c` novo (véu, painel de 260 px, quatro destinos, rodapé com
  `coletor_id`/fw/cfg) e o puxador de 16 px do shell ganhou toque e arrasto.
  A gaveta vive na tela, não na camada de conteúdo — sobrevive às reconstruções
  do dashboard.
  **Verificado por captura:** fechada, o painel é pixel a pixel igual a
  `t5-sem-alarmes.png` fora dos dígitos do mock (2006 px diferentes, todos nas
  duas linhas dos valores); aberta, painel de 260 px medido, véu a escurecer o
  resto, Diagnóstico/Configuração normais e Histórico/Sobre apagados; aberta com
  a coluna de alarmes presente, as duas coexistem sem se sobreporem (U6).
  PNG em `docs/capturas/t6-*.png`.
  **Falta a confirmação do Afonso:** o toque e o arrasto no puxador — a gaveta
  foi aberta por código temporário (revertido) porque não há dedos deste lado.
  **Desvios ao plano:** (1) o plano dava um único `ativo` aos destinos, e com
  todos inactivos nesta task os quatro ficavam apagados — separou-se aparência
  (`futuro`) de comportamento (`tela != NULL`); (2) o LVGL 9 não tem borda
  tracejada (só `line_dash_*`, para `lv_line`), então o "tracejado" do spec §6 é
  um item sem preenchimento, com borda e texto cinzentos a 60% de opacidade;
  (3) o puxador sobe para a frente do painel quando a gaveta abre — com 260 px
  ancorados em x=0 ficava tapado, e "fecha por toque no puxador" (spec §6) era
  impossível; (4) a marca central do puxador teve de perder o
  `LV_OBJ_FLAG_CLICKABLE` que o LVGL dá por omissão, senão engolia o toque no
  centro exacto do alvo; (5) `ui_voltar_ao_dashboard` não foi escrito — nenhuma
  tela cheia é alcançável ainda, e ele nasce com o botão de voltar da Task 7.

- 2026-07-28 — **UI Task 5** — coluna de alarmes com esteira ([plano](docs/superpowers/plans/2026-07-28-ui-coletor-dashboard.md)).
  `ui_alarmes.c` novo (coluna condicional de 160 px, esteira contínua, gradientes
  nas duas bordas, cartão sem botão), `ui_dashboard_ajustar_largura` a reflurar a
  grade entre 784 e 624 px, e o mock a alimentar `ui_alarme_mostrar/esconder`.
  Primeiro consumidor do `ui_dashboard_ir_para_sensor` (U7).
  **Verificado por captura:** sem alarmes a coluna não existe e os tiles medem
  ~380 px; com 1 alarme a coluna entra e os tiles caem para ~306 px; com 2 alarmes
  o cabeçalho diz `[2]`, o mais recente (CAM-06) está em cima e o rodapé marca
  `2/3`, que é a página do CAM-06 — o salto do U7 a funcionar. Com 8 alarmes
  forçados, duas capturas a 4 s de intervalo mostram os cartões em posições
  diferentes e os gradientes nas duas bordas. PNG em `docs/capturas/t5-*.png`.
  **Falta a confirmação do Afonso:** o congelamento ao toque (não há dedos aqui).
  **Desvios ao plano:** (1) o plano reconstruía a fita a cada leitura e punha o
  deslocamento a zero — a esteira nunca teria andado; passou a coalescer por
  `fita_suja` na batida do timer; (2) a fita duplica-se quando transborda, senão
  a coluna esvaziava-se até ao salto de volta; (3) a velocidade vem mesmo do
  `ui_esteira_px_s` (acumulador de milésimos de px) em vez de 1 px por batida
  fixa; (4) os gradientes do spec §5.2 e a contagem no cabeçalho faltavam no
  plano; (5) `ui_dashboard_reconstruir` repõe a página corrente — sem isso o
  refluxo da grade desfazia o salto do U7; (6) `ui_alarmes_ativos()` não foi
  escrito: ninguém o consome.

- 2026-07-28 — **UI Task 4** — carrossel e congelamento ao toque ([plano](docs/superpowers/plans/2026-07-28-ui-coletor-dashboard.md)).
  Timer de 8 s no `ui_dashboard.c`, indicador `n/m` no rodapé, `ui_definir_ritmo`
  e `ui_dashboard_ir_para_sensor` (para a Task 5 usar). **Step 0 feito:**
  `ui_movimento_permitido()` passou a tratar `ultimo_toque_ms == 0` como "nunca
  ninguém tocou" (bloqueava o carrossel nos primeiros 15 s de boot) e o
  `RETOMA_MS` hardcoded deu lugar a `ui_retoma_s`.
  **Verificado por captura:** 7,2 s de uptime → `1/3` (CAM-01..04); 12,4 s →
  `2/3` (CAM-05, CAM-06, AMB-01, AMB-02) — arranca sem esperar os 15 s. Ciclo
  `3/3 → 1/3` confirma o wrap. Com densidade 12 há uma página só: sem indicador
  e sem rodar em 20 s. PNG em `docs/capturas/t4-*.png`.
  **Falta a confirmação do Afonso:** o congelamento ao toque (não há dedos aqui).
  **Desvio ao plano:** o plano definia `ui_retoma_s` no `ui.c` (Step 0) e no
  `ui_dashboard.c` (Step 2) — duas definições, erro de link. Ficou no
  `ui_dashboard.c`. E o rodapé esconde o indicador com uma página só, como o
  spec §4 manda; o plano só mandava escrever `1/1`.

- 2026-07-28 — **screen-dump Tasks C1/C2/C3** ([plano](docs/superpowers/plans/2026-07-28-esp32-screen-dump.md)).
  `components/esp32_screen_dump/` (lê o framebuffer RGB, envia binário cru pelo
  USB Serial/JTAG com CRC32), `tools/snap.py` (recebe e grava PNG), e a ligação
  ao firmware (`ui_painel()`, adaptadores do mutex, arranque no `main.c`).
  **18 capturas seguidas, CRC certo nas 18**, 768 000 bytes cada, 1,10–1,19 s
  (~670 KB/s em Windows). PNG em `docs/capturas/dashboard-{1,2,3}.png` —
  **falta a confirmação visual do Afonso**.
  **Desvios ao plano:** (1) o problema dos logs a caírem no meio do binário
  resolvido com filtro global `esp_log_set_vprintf` em vez de flag por sítio de
  log, e o `[coletor] vivo` passou de `printf` a `ESP_LOGI` para lá caber;
  (2) o teste do azul do boot é inalcançável — substituído por conferência das
  cores contra `ui_tema.h` quantizado a RGB565; (3) `snap.py` tem de abrir a
  porta com DTR/RTS desligados, senão reinicia a placa. Armadilhas 13 e 14 em
  [docs/ARMADILHAS-ESP32-LVGL.md](docs/ARMADILHAS-ESP32-LVGL.md).
  **Task C4 (repositório próprio) não feita** — precisa de autorização do Afonso.

- 2026-07-28 — **UI Task 3** — grade de sensores ([plano](docs/superpowers/plans/2026-07-28-ui-coletor-dashboard.md)).
  `ui_dashboard.c` novo (tiles com densidade 1/4/6/12, paginação por `lv_tileview`,
  três estados do tile), `ui_mock.c` com 12 sensores falsos, e a API pública
  `ui_registrar_sensor` / `ui_atualizar_leitura` / `ui_definir_densidade` no `ui.c`.
  Build SUCCESS, gravado, as quatro densidades sobem sem panic. Falta a
  confirmação visual do Afonso.
  **Desvio ao plano:** registar N sensores reconstruindo a grade N vezes fazia a
  rajada de boot disparar o interrupt watchdog (boot loop) — o ISR do bounce
  buffer do painel RGB não tem folga com a PSRAM a 40 MHz. A reconstrução passou
  a ser coalescida (`ui_dashboard_marcar_sujo` + `ui_dashboard_aplicar_pendente`
  na tarefa do LVGL). Ver "Pendente / infra" abaixo.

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
