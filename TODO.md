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
- [ ] T13 — UI: bring-up do painel + dashboard (LVGL)
- [ ] T14 — UI: detalhe, diagnóstico, alarme, provisionamento
- [ ] T15 — Loop principal, rollover, watchdog
- [ ] T16 — Flash encryption + secure boot v2
- [ ] T17 — Validação E2E contra `ingestao/validador.py` (**critério de aceitação**)
- [ ] T18 — Rotação do SD + confirmação de download (`sentinela/coletado/...`)

### Fora deste plano
- [ ] Lado Python (repo `odoo_sentinela`): `hub/coletores_externos.py`, `enviador_sftp` por coletor, `api/config_publisher.py` por coletor, campos FTP em `sensor_monitor.coletor`
- [ ] Decidir tratamento do "parcial órfão" (design §10) — não bloqueia firmware

## Feito

- 2026-07-27 — **T0 Bootstrap**. `pio test -e native` PASS (1 teste); `pio run -e coletor` SUCCESS;
  upload + `[coletor] vivo` confirmado na placa, com `esp_psram: SPI SRAM memory test OK`.
  Levantamento em [docs/HARDWARE.md](docs/HARDWARE.md): microSD é SPI (GPIO11/12/13, CS via
  CH422G EXIO4), **sem conflito com o painel RGB** → condição de parada do plano não acionada.
  Duas armadilhas de ambiente resolvidas e registadas em [docs/BUILD.md](docs/BUILD.md):
  build não pode correr no Git Bash (MSYS quebra o `idf_tools.py` em silêncio) e `click` teve
  de ser fixado em 8.1.8 (8.2+ quebra o esptool).
