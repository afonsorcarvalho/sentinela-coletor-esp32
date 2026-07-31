# Arquitetura do firmware — Coletor Sentinela (ESP32-S3-Touch-LCD-4.3B)

Documento técnico de referência do programa que corre no coletor. Cobre visão
geral do sistema, hardware, mapa de módulos, fluxo principal e o contrato de
arquivo assinado. Não duplica o que já está detalhado em outro lugar — nesses
casos, aponta para o documento fonte.

Documentos relacionados:
- [docs/HARDWARE.md](HARDWARE.md) — levantamento completo de pinagem e periféricos da placa.
- [docs/BUILD.md](BUILD.md) — ambiente de build (PlatformIO/ESP-IDF), partições, flags.
- [docs/UI.md](UI.md) — telas e comportamento da interface LVGL.
- [docs/ARMADILHAS-ESP32-LVGL.md](ARMADILHAS-ESP32-LVGL.md) — catálogo de armadilhas por sintoma.
- [docs_sentinela/1-HANDOFF-LEIA-PRIMEIRO.md](../docs_sentinela/1-HANDOFF-LEIA-PRIMEIRO.md) — contrato de dados, fonte de verdade externa.
- [docs_sentinela/2-DESIGN.md](../docs_sentinela/2-DESIGN.md) — decisões de design do sistema completo (coletor + hub + servidor).
- [TODO.md](../TODO.md) — estado corrente, tarefas em curso e pendentes.

---

## 1. Visão geral do sistema

O coletor ESP32-S3 é o dispositivo físico do projeto Sentinela (monitoramento
regulatório RDC 15, câmaras frias hospitalares). Lê sensores analógicos por
RS-485/Modbus RTU, converte para grandeza de engenharia, avalia alarme,
mostra numa tela LCD touch local, publica telemetria por MQTT e grava um
arquivo diário assinado digitalmente no cartão SD. A telemetria é
conveniência; o arquivo assinado é a prova, e é a razão de o aparelho
existir.

Topologia:

```
sensores (4-20 mA) → transdutor Modbus RTU → COLETOR ESP32-S3
    → escala/calibração → detector de alarme
    → [tela LCD] + [cartão SD, arquivo assinado] + [MQTT]
    → Hub Raspberry Pi (puxa arquivos por FTP, publica MQTT, encaminha por SFTP)
    → servidor (ingestão, TimescaleDB, Odoo)
```

Este design inverte a arquitetura anterior do projeto (RS-485 lido por um Hub
Pi central via `hub/*.py`): o coletor passa a ser o ponto de leitura do
barramento, e opera **sob** um hub, nunca autônomo (decisão D1 do design). Um
hub agrega N coletores; cada coletor tem `coletor_id` e chave ECDSA próprios.

O **contrato de dados** — formato de arquivo, cadeia de hash, assinatura,
tópicos MQTT — é definido no repositório Python `odoo_sentinela`
(`contrato/formato.py`, `contrato/identidade.py`, `ingestao/validador.py`) e
tratado como fonte de verdade externa e congelada. O firmware C reimplementa
esse contrato byte a byte; o critério de aceitação é sempre
`ingestao/validador.py` — "verde lá é firmware certo, vermelho é firmware
errado, nunca o validador" (ver §5).

**Estado no momento deste documento** (ver [TODO.md](../TODO.md) para o
detalhe atualizado): **o coletor produz prova.** A cadeia está fechada de
ponta a ponta — RS-485 → escala/calibração → detector → linha assinada no
cartão → selagem — e um `.txt` selado pelo laço de produção foi aceite pelo
`ingestao/validador.py` real. A identidade e os limiares deixaram de ser
inventados: vêm do Odoo por MQTT retido (§5.1).

O que ainda não foi visto: uma leitura de **transdutor real** dentro de um
ficheiro assinado. O caminho está provado com 318 linhas, mas todas com
`status_leitura = sensor_offline`, porque o barramento da placa de teste
estava mudo. O número lá dentro ainda não veio de um sensor.

---

## 2. Hardware

Placa **Waveshare ESP32-S3-Touch-LCD-4.3B** (modelo industrial: RS-485 + CAN
+ IO isolado + RTC + bateria — distinto do modelo "4.3" sem "B"). Pinagem e
periféricos completos em [docs/HARDWARE.md](HARDWARE.md). Resumo do que
importa para entender o firmware:

| Periférico | Como é acessado | Observação |
|---|---|---|
| Painel RGB 800×480 (ST7262) | `esp_lcd`, framebuffer em PSRAM | `pclk_hz` 16 MHz, bounce buffer `h_res×10`, cache de linha 64B (ver §6) |
| Touch GT911 | I2C, IRQ=GPIO4 | RST no CH422G (EXIO1) |
| Expansor CH422G | I2C, protocolo sem registrador | Controla backlight, `LCD_RST`, `TP_RST`, `SD_CS` (EXIO4), `DO0`/`DO1` (saídas isoladas) |
| Cartão SD (TF) | SPI (MOSI=11/SCK=12/MISO=13), CS via CH422G | Sem pino de detecção — presença é sondada por software (§4, §6) |
| RS-485 (Modbus RTU) | UART1 remapeada, GPIO43=RXD/GPIO44=TXD | Sem pino DE/RE; console migrou para USB Serial/JTAG por isso |
| RTC PCF85063 | I2C, `0x51` | Disponível no hardware, não ligado ainda no firmware (fonte de hora hoje é só SNTP) |
| Buzzer | DO0 do CH422G | Open-drain, lógica invertida — escrever 0 aciona, 1 desliga (§6) |

Faixa de operação da placa é 0–65 °C (grau produto, não industrial) — risco
de projeto registrado: instalação em câmara fria exige o coletor fora da
câmara.

---

## 3. Módulos (`src/`)

### 3.1 Criptografia e contrato de dados

| Módulo | Arquivos | Responsabilidade |
|---|---|---|
| Assinador ECDSA | `crypto/assinador.{c,h}` | Assina hashes com chave P-256 via mbedTLS. Só compila no alvo. Ver §5. |
| SHA-256 | `crypto/sha256.{c,h}` | Vendorizado (B-Con/crypto-algorithms), C puro, roda no alvo e no host (`env:native`). |
| Base64 | `crypto/base64.{c,h}` | RFC 4648 escrito à mão, para não trazer dependência ausente no `env:native`. |
| Formato do arquivo | `contrato/formato.{c,h}` | Cabeçalho canônico, semente e encadeamento de hash, linha de leitura/alarme, rodapé selado. Ver §5. |
| Formatação numérica | `contrato/fmt_num.{c,h}` | `fmt_coef`/`fmt_valor` — replica exatamente os bytes que o `contrato/formato.py` produziria. |

### 3.2 Medição e alarme

| Módulo | Arquivos | Responsabilidade |
|---|---|---|
| Leitura Modbus | `medicao/leitor.{c,h}` | Orquestra a leitura RS-485 por canal (`canal_cfg_t`, `leitura_t`); falha de transação marca todos os canais como `sensor_offline`. |
| Escala/calibração | `medicao/escala.{c,h}` | Bruto (mA) → engenharia: `escala_map` (linear), `escala_calibrar` (ganho/offset), `escala_status` (gate de plausibilidade). |
| Filtro | `medicao/filtro.{c,h}` | EWMA (`filtro_ewma`); primeira amostra passa intacta. |
| Modbus RTU | `modbus/rtu.{c,h}` | Protocolo puro: `rtu_crc16`, `rtu_montar_leitura`, `rtu_parse_resposta` (distingue erro de barramento de exceção Modbus). |
| Driver do transdutor | `modbus/n4aib16.{c,h}` | N4AIB16 (16 canais analógicos, FC04): `n4aib16_bruto_para_ma`. |
| Detector de alarme | `alarme/detector.{c,h}` | Histerese por sensor (N consecutivas para entrar, margem de folga para sair). Única fonte válida da direção da violação — a UI nunca deduz isso dos limites. |

### 3.3 Rede

| Módulo | Arquivos | Responsabilidade |
|---|---|---|
| WiFi | `rede/wifi.{c,h}` | Estação, credenciais em NVS, não bloqueante. |
| Relógio | `rede/relogio.{c,h}` | Hora via SNTP; `relogio_valido()` faz teste de sanidade (data < 2025 = não sincronizado). |
| Cliente MQTT | `rede/mqtt_cliente.{c,h}` | Telemetria, alarme, status retido (heartbeat) com LWT. MQTT é conveniência, não prova — falha nunca propaga para o ciclo de leitura. |
| Payload MQTT | `rede/mqtt_payload.{c,h}` | Montagem pura dos JSONs, testável no host, nunca trunca em silêncio. |
| Agente de config | `rede/config_agente.{c,h}` | Config retida do Odoo → validação → NVS. Metade pura (parse, regra de versão, fallback RDC 15) testada no host; metade atrás de `#ifdef ESP_PLATFORM` (NVS, MQTT). É a **fronteira de confiança** do firmware: toda string que chega ao cabeçalho assinado é validada aqui. Esquema em §5.1. |

### 3.4 Armazenamento e avisos

| Módulo | Arquivos | Responsabilidade |
|---|---|---|
| SD | `armazenamento/sd.{c,h}` | Monta via SPI (CS pelo CH422G), sonda presença nos dois sentidos (sem pino dedicado), append com flush obrigatório por linha. SD é arquivo permanente — nunca formatado em falha de montagem. |
| Arquivo diário | `armazenamento/arquivo.{c,h}` | O `.parcial` com cabeçalho e `hdr_sig`, uma linha assinada por leitura, retoma da cadeia, reparação de cauda e selagem para `.txt`. Verifica CADA linha ao retomar, ao contrário do `hub/arquivo_diario.py`, que confia no ficheiro — no FatFs um corte de energia deixa cauda truncada ou lixo. **Nunca apaga um ficheiro que não consegue provar que não vale nada:** um `.parcial` ilegível vai para `.corrompido`, não é escrito por cima. Ver §4.1 e §5. |
| Padrão de aviso | `aviso/padrao.{c,h}` | Módulo puro (sem hardware/FreeRTOS/LVGL): decide *quando* soar, por origem (sensor/sistema) e política de silêncio. |
| Buzzer | `aviso/buzzer.{c,h}` | Aciona DO0 conforme `padrao.c`; é aqui que vive a inversão de polaridade. |

### 3.5 Interface (LVGL)

Detalhe completo em [docs/UI.md](UI.md). Resumo dos arquivos em `src/ui/`:

`ui.c`/`ui.h` (API pública, mutex do LVGL, dono do CH422G), `ui_dashboard.c`
(grid de tiles, densidades 1/4/6/12, carrossel), `ui_detalhe.c` (histórico do
sensor via `lv_chart`), `ui_diag.c` (diagnóstico do barramento Modbus),
`ui_alarmes.c` (esteira de alarmes ativos), `ui_historico.c` +
`ui_historico_dados.c` (anel de 50 episódios em RAM), `ui_config.c`
(provisionamento: PIN, WiFi, broker, `coletor_id`, QR da chave pública),
`ui_gaveta.c` (menu lateral), `ui_calc.c` (geometria pura, testável no host),
`ui_mock.c` (gerador de dados falsos — órfão desde que `coleta.c` assumiu,
mantido como ferramenta de bancada), `ui_tema.h`, `fonte_valor_96.c`.

### 3.6 Aplicação

`app/main.c` e `app/coleta.c` — ver §4.

---

## 4. Fluxo principal (`app/main.c` + `app/coleta.c`)

`app_main()` (compilado só fora de `UNIT_TEST`/`PIO_UNIT_TESTING`):

1. `ui_iniciar()` — primeiro de tudo, porque cria o barramento I2C e o CH422G
   onde mora o CS do SD.
2. `armazenamento_montar_sd()` — se ok, grava uma linha em `arranques.txt`
   (prova de que o append chega ao cartão); se falhar, só loga aviso (nunca
   formata).
3. `config_agente_iniciar()` — carrega a configuração do NVS (ou o fallback
   RDC 15) e **registra o callback de config antes do `mqtt_iniciar()`**: a
   config é retida, o broker entrega-a no instante da subscrição, e registrar
   depois seria perder a única entrega até o Odoo republicar.
4. `wifi_iniciar()` — se há SSID em NVS, encadeia `relogio_iniciar()` (SNTP) e
   `mqtt_iniciar()`. Tudo não bloqueante: o coletor tem de arrancar e medir
   mesmo sem rede.
5. Estado inicial do aviso de "sem cartão" (UI + buzzer), antes do primeiro
   ciclo de coleta.
6. `buzzer_iniciar()`.
7. `coleta_iniciar()` — cria a tarefa FreeRTOS principal.
8. Inicia `screen_dump` (framebuffer bruto via USB Serial/JTAG, ferramenta de
   captura) e `touch_inject` (injeção sintética de toque para testes
   automatizados, via um segundo `lv_indev_t`).
9. Loop infinito: `ESP_LOGI(TAG, "vivo")` a cada 1 s. Usa `ESP_LOGI`, não
   `printf`, porque `screen_dump` filtra logs durante a transmissão binária.

`coleta_iniciar()` cria a tarefa `tarefa_coleta` (stack 4096, prioridade 3),
loop infinito a ~1 s nominal (não determinístico — timeouts Modbus alongam o
ciclo real quando o barramento está mudo). Cada volta:

1. `montar_canais()` monta a tabela fixa de `N_CANAIS=2` (`SNR-ESP32-01`
   temperatura, `SNR-ESP32-02` pressão diferencial) — sensor_id, área e
   limiares de alarme ainda **hardcoded**. A T11 já entrega a configuração
   validada (`config_vigente()`), mas **o loop de coleta ainda não a lê**: essa
   troca é a tarefa de ligação, junto com arquivo e assinador (ver TODO.md).
2. `leitor_iniciar()` sobe o UART do Modbus (UART1, TX=44/RX=43, 9600 8N1).
3. Loop de coleta por ciclo:
   - `leitor_ler_dispositivo()` lê os canais.
   - `detector_avaliar()` decide entrada/saída de alarme por canal.
   - Se há hora válida (`relogio_iso8601`), publica telemetria e — se houve
     evento — alarme via MQTT.
   - **Grava a linha assinada** no arquivo do dia — toda a leitura, com o seu
     `status_leitura` real, e não só as `ok`: um dia sem linhas é
     indistinguível de um coletor que nunca correu, e a coluna existe para
     essa diferença (design §172). Evento de alarme vai para o segundo
     ficheiro.
   - Atualiza a UI (`ui_atualizar_leitura`, `ui_alarme_mostrar`/`_esconder`).
   - Aciona `aviso_sensor()` (buzzer) conforme o estado de alarme.
4. Atualiza diagnóstico (`ui_diag_atualizar`, `ui_diag_atualizar_rede`) e a
   barra de status a cada ciclo.
5. Publica status MQTT retido a cada `BATIMENTO_US`, medido em microssegundos
   com `esp_timer_get_time()`, com a `config_version` realmente aplicada — é
   por esse número que o Odoo vê o drift entre desejada e aplicada. Leva
   também a folga de pilha da tarefa, de modo que a margem se mede sozinha em
   vez de depender de uma medição avulsa.
6. Sonda presença do SD a cada `SD_VERIFICA_US` (5 s reais, medidos em
   microssegundos) via `armazenamento_reavaliar()`.
7. Atualiza aviso de "sem cartão" (UI + buzzer) todo ciclo, não só na
   transição, para não haver duas fontes discordantes.

Não há máquina de estados explícita: é um loop sequencial por canal,
orientado a efeitos colaterais (gravar, publicar, atualizar UI, avaliar
alarme). A tabela de canais **não é fixa**: vem do agente de config (§5.1) e é
adotada por `adoptar_canais()`.

### 4.1 O arquivo dentro do laço

Quatro regras que o laço tem de respeitar, cada uma paga com um defeito
encontrado em revisão ou na bancada:

- **O instantâneo da config está preso ao DIA**, não a "há ficheiro aberto".
  O cabeçalho canônico é hasheado uma vez na criação e a cadeia corre a partir
  dele, portanto trocar identidade ou fuso a meio do ficheiro deixaria o resto
  do dia sob um cabeçalho que já não o descreve. A primeira versão prendia-o a
  `s_arquivando`, que o `largar_arquivos()` limpa também em falha de escrita e
  em remoção do cartão — bastava um `fsync` falhado para uma config nova
  entrar a meio do dia, e se ela corrigisse o `hub_id` o nome do ficheiro
  mudava, nascia um segundo `.parcial` e o primeiro ficava órfão sob um nome
  que a varredura nunca mais consegue formar.
- **Selar antes de abrir.** O `arquivo_abrir` fecha o dia anterior sem o selar;
  na viragem chama-se `selar_dia()` primeiro, e captura-se `data_atual` antes,
  porque o `arquivo_selar` limpa-o.
- **Varredura de órfãos no arranque** (`arquivo_selar_orfaos`), em duas
  passagens — recolher as datas e só depois selar, porque selar renomeia e
  renomear durante um `readdir` não é seguro no FatFs.
- **Sem identidade não se grava nem se alarma.** O fallback RDC 15 não tem
  `map`, portanto os seus canais comparariam contagens cruas de ADC contra
  18–22 °C. `config_identidade_completa()` nomeia esse estado e a UI mostra
  "por configurar" em vez de um número que não quer dizer nada.

Tudo isto corre na **tarefa de coleta**, e tem de continuar assim: a sonda do
cartão e a escrita partilham o SPI e o expansor I2C do CS, e nada as
serializa a não ser estarem na mesma tarefa.

---

## 5. Contrato de arquivo assinado

Formalmente definido no repositório Python `odoo_sentinela`
(`contrato/formato.py`, `contrato/identidade.py`, `ingestao/validador.py`) e
reimplementado byte a byte em `src/contrato/formato.{c,h}` +
`src/crypto/{sha256,base64,assinador}`.

**Formato do arquivo** (schema_version 3 — divergente do spec histórico
`esp32_coletor_spec.md`, que descreve WiFi/Ethernet e assinatura por dia, já
desatualizado):

- Dois arquivos diários por coletor: leituras e alarmes.
- Colunas de leitura (`COLUNAS_LEITURAS`):
  `seq|timestamp|sensor_id|area_id|tipo_medida|valor|unidade|protocolo_origem|status_leitura|cert_ver|cal_ganho|cal_offset|hash|sig`
- Colunas de alarme (`COLUNAS_ALARMES`):
  `seq|timestamp|sensor_id|area_id|tipo_medida|tipo_evento|tipo_violacao|valor|limite_min_vigente|limite_max_vigente|hash|sig`
- Cabeçalho canônico (`formato_montar_cabecalho`) inclui `schema_version`,
  `tipo_arquivo`, `coletor_id`, `hub_id`, `cliente_id`, `site_id`,
  fingerprint, data de referência, offset de timezone e versão de firmware —
  seguido de uma linha `# hdr_sig: <base64>` que assina a **semente** da
  cadeia (não o cabeçalho + essa própria linha).
- **Cadeia de hash**: semente = `SHA256(cabeçalho canônico)`
  (`formato_hash_seed`); cada linha = `SHA256(hash_anterior + linha sem hash
  e sem sig)`. A cadeia não atravessa a meia-noite — cada dia começa uma
  cadeia nova a partir do próprio cabeçalho.
- **Assinatura**: ECDSA P-256/SHA-256, **por linha**, não uma assinatura
  diária. O rodapé (`formato_rodape`) sela o arquivo com
  `total_linhas`/`total_eventos`, `hash_final` (hash da última linha) e uma
  assinatura própria sobre esse hash final.
- **Ponto crítico de implementação**: a assinatura é sobre os **64
  caracteres ASCII do hash em hexadecimal**, não sobre os 32 bytes crus que
  ele representa — documentado em `assinador.h` e replicado em
  `assinador_assinar_hash()` (o `mbedtls_pk_sign` roda sobre a string hex de
  64 bytes). Um erro aqui produz assinaturas "válidas" que o validador do
  servidor rejeita silenciosamente, sem sintoma nenhum do lado do firmware.
- Regras invioláveis (`docs_sentinela/1-HANDOFF-LEIA-PRIMEIRO.md` §5):
  `|`, `\n`, `\r` proibidos em qualquer identificador (proibição na origem,
  sem escaping); flush por linha obrigatório; reboot no meio do dia deve
  **retomar** a cadeia reconstruindo o estado do arquivo existente, nunca
  recomeçar; arquivo de alarmes é gerado e selado todo dia mesmo com zero
  eventos (prova positiva de monitoramento); timestamps ISO-8601 com offset,
  segundos, sem microssegundos.

**Identidade e assinatura** (`crypto/assinador.{c,h}`):

- Chave privada EC P-256 gerada no primeiro boot, persistida em NVS
  (namespace `coletor`, chave `ec_priv`), **sem recuperação possível** — um
  `nvs_flash_erase` obriga a re-enrolar o coletor no Odoo.
- API: `assinador_iniciar()` (carrega ou gera), `assinador_assinar_hash()`,
  `assinador_pubkey_pem()`, `assinador_fingerprint()`.
- Fingerprint = SHA-256 do DER SubjectPublicKeyInfo, hex maiúsculo com `:`
  entre octetos — mesmo formato do `fingerprint_de_publica()` do servidor.
- Único módulo do repositório com teste no hardware real
  (`test/test_target_cripto`), não no host.

**Que a chave é irrecuperável é a premissa que desenha o módulo**, e a revisão
encontrou cinco caminhos que a destruíam. Todos fechados; o desenho só se
entende à luz deles:

- **Nenhum `nvs_flash_erase` no código.** Havia dois, em `ui/ui_config.c` e
  `rede/wifi.c`, no ramo de erro do `nvs_flash_init`. Bastava a partição encher
  — coisa que a T11 vai fazer ao empurrar `mqtt_host`, `coletor_id` e `hub_id`
  — para o dispositivo se re-identificar sozinho com um aviso no log. Perder o
  PIN custa dez segundos; perder a chave custa a identidade. Verificado que a
  remoção não parte o primeiro arranque: uma partição virgem segue o caminho
  `mFreePageList → activatePage → ESP_OK`, e o `NO_FREE_PAGES` só vem de uma
  compactação falhada numa partição mesmo cheia — o `erase` nunca serviu esse
  caso.
- **Marcador `ec_gen`.** O NVS colapsa um item com CRC partido em
  `ESP_ERR_NVS_NOT_FOUND`, ou seja *corrompida* e *ausente* são indistinguíveis,
  e a resposta natural — gerar — apagaria o último vestígio. O marcador separa
  os dois casos: se existe e a chave não carrega, o módulo **recusa**, fica em
  `pronto == 0` e devolve `ASSINADOR_ERRO_IDENTIDADE_PERDIDA`. É escrito na
  geração **e** na primeira carga bem-sucedida que o encontre em falta — sem
  essa segunda escrita a protecção nunca armaria em placas anteriores a ela,
  que foi exactamente o defeito apanhado (o `nvs_commit` do IDF é um no-op,
  portanto as duas escritas não são atómicas).
- **O contexto novo só substitui o antigo depois de carregar bem.**
  `assinador_iniciar()` trabalha num `mbedtls_pk_context` local; uma releitura
  falhada liberta o local e deixa a chave viva intacta.
- **Um mutex** partilhado pelas quatro funções, porque `MBEDTLS_THREADING_C`
  está desligado e o `mbedtls_pk_sign` mexe no DRBG mesmo com ECDSA
  determinístico. A coleta assina e a UI lê a pubkey para o QR.
- **O DER da chave privada é zerado** depois de usado: o `esp_core_dump` grava
  as pilhas das tarefas, e um panic levaria a chave para a partição de coredump.

**Invariante:** `assinador_iniciar()` corre **uma vez, no arranque, antes de
qualquer tarefa**. As outras três devolvem `-1` enquanto o mutex não existir, o
que torna a regra verificável em vez de suposta.

**Custo de pilha, medido e não estimado:** `uxTaskGetStackHighWaterMark` deu
336 bytes livres de 3584, ou seja ~3250 de pico — com o `pk_verify` que só o
teste faz. A tarefa `coleta` tem 4096 e já lá gasta ~1,9 kB no
`formato_linha_alarme`. **A T8 tem de subir essa pilha antes de ligar o
assinador ao laço**, e confirmar de novo com o watermark.

**Feito na T8, e o número:** `coleta` passou para 8192. A suite
`test_target_arquivo` corre numa tarefa com esse mesmo nome e tamanho e
imprime a marca de água no fim — **2304 bytes livres de 8192**, ou seja
~5890 de pico para `formato_linha_leitura` → `assinador_assinar_hash` →
FatFs → SPI, mais o frame do Unity e ~1,1 kB de buffers do próprio teste.
Descontando o teste sobram ~4,8 kB, ainda acima dos 4096 antigos: **o laço
com o assinador não caberia na pilha anterior.** É um **limite superior** da
folga em produção, não o número final: a medição foi feita numa tarefa sem os
frames do Modbus/leitor por baixo. Baixar de 8192 exige repetir a medição.

**Validação**: o critério de aceitação do formato é sempre
`ingestao/validador.py` do repositório Python.

**Estado de implementação**: fechado. `formato.c` (testes de host),
`assinador.c` (teste de alvo) e agora `armazenamento/arquivo.c` (teste de
alvo, T8) existem e passam. `formato_encadear()` deixou de ser `static` — o
`arquivo_reparar_cauda` trabalha sobre linhas de *texto* lidas do cartão e
não pode passar por `formato_linha_*` — e as constantes de buffer
(`FORMATO_LINHA_MAX` 577, `FORMATO_RODAPE_MAX` 256, `FORMATO_HASH_HEX` 65)
entraram em `formato.h`. Um `.txt` selado pela placa real foi aceite pelo
`ingestao/validador.py` real (`status_validacao: valido`, 3 leituras) —
ver [BUILD.md](BUILD.md).

**Divergência deliberada da referência Python** (`hub/arquivo_diario.py`
`reconstruir_estado`): lá o conteúdo do arquivo é tomado como bom e os elos
são apenas somados. Aqui **cada linha é reconferida** na retomada e o
arquivo é truncado a partir da primeira divergente. No FatFs uma queda de
energia entre gravar o setor e atualizar a FAT deixa cauda truncada ou lixo,
e semear a cadeia com isso produz um arquivo que o servidor recusa
**inteiro** — não só a linha ruim — sem sintoma nenhum do lado do coletor.

### 5.1 Contrato de configuração (MQTT retido) — de onde vêm os ids do cabeçalho

Os quatro identificadores do cabeçalho canônico (`coletor_id`, `hub_id`,
`cliente_id`, `site_id`) e os limiares de alarme **não são do firmware**: descem
do cadastro do Odoo. É por isso que este esquema é parte do contrato e não
configuração local.

- **Tópico:** `sentinela/config/coletor/{coletor_id}`, retido, QoS 1.
- **Contraparte que tem de produzir exatamente isto:**
  **`api/config_publisher.py`** do repositório `odoo_sentinela`. Hoje esse
  módulo publica **YAML por SFTP para o hub Raspberry Pi** e *exclui* identidade
  e credenciais; o publicador **por coletor** ainda não existe. O esquema abaixo
  espelha o dict que o serializador do Odoo já monta por canal, para que
  escrevê-lo seja uma transformação pequena e não um segundo esquema.
- **Lado do firmware:** `src/rede/config_agente.{c,h}` (a versão canônica e
  comentada do esquema está no `.h`).

```json
{ "config_version": 7, "coletor_id": "COL-ESP32-01", "hub_id": "HUB-0001A2F3",
  "cliente_id": "CLI-000123", "site_id": "SITE-0001",
  "timezone_offset": "-03:00", "intervalo_leitura_s": 60,
  "alarme_n": 3, "alarme_margem": 0.0,
  "canais": [ {
    "ch": 1, "sensor_id": "SNR-EXP-TEMP-01", "area_id": "AREA-EXPURGO",
    "tipo_medida": "temperatura", "unidade": "C", "protocolo_origem": "4-20ma",
    "map": {"in": [4,20], "out": [-50,150]},
    "faixa_min": -40.0, "faixa_max": 140.0,
    "filtro": {"tipo": "ewma", "alpha": 0.3},
    "calibracao": {"cert_ver": 3, "ganho": 0.965, "offset": -0.12},
    "limite_min": 18.0, "limite_max": 22.0
  } ] }
```

**A ausência de uma chave significa alguma coisa, e não é zero** — o
serializador do Odoo omite conforme os flags do cadastro:

| Chave ausente | Significado |
|---|---|
| `map` | sem escala (`tem_map = 0`) — não é escala 0..0 |
| `faixa_min` / `faixa_max` | sem gate de plausibilidade **desse lado** |
| `filtro` | `alpha = 0`, que o código já trata como EWMA desligado |
| `calibracao` | `cert_ver 0`, `ganho 1.0`, `offset 0.0` |
| `limite_min` / `limite_max` | sem limiar de alarme desse lado |

`area_id` e `tipo_medida` podem vir **`null`** (relação vazia no Odoo) e viram
string vazia — nunca `"(null)"` dentro de uma linha assinada. `registro` só
existe para o driver `generico`; esta placa **ignora a chave**, não recusa a
configuração por causa dela.

**Lacuna conhecida, do lado do Odoo:** o serializador de canais **não emite**
`limite_min`/`limite_max` — os limiares vivem no modelo `alarm_threshold`. O
publicador por coletor tem de fazer o join. Até lá um coletor só tem limiares
se vierem do fallback regulatório.

**Regras que o agente aplica** (`config_agente.c`, 55 testes de host em
`test/test_config`; 43 mutações, cada uma derrubando exatamente o teste
pretendido):

- Config com `config_version` **menor ou igual** à aplicada é ignorada.
- Config que **não valida não substitui a vigente** — a vigente só cai depois de
  a nova estar inteira. Em erro, a struct de saída fica **zerada**.
- **Toda** string vinda da configuração é validada: `|`, `\n` e `\r` são
  recusados em qualquer campo (um `\n` **forja uma linha de cabeçalho** dentro
  da região assinada); os quatro ids que formam caminho recusam ainda vazio,
  `.`, `..`, `/` e `\` — as mesmas regras do `validar_segmento_path` do
  `contrato/formato.py`. Alargar um lado exige alargar o outro.
- Nada é truncado: campo que não cabe recusa a configuração inteira. Mais de
  16 canais recusa também — canal cortado em silêncio é sensor que deixa de ser
  registrado sem sinal nenhum. `ch` repetido recusa (seria uma transação Modbus
  e uma linha a mais por ciclo para a mesma entrada física).
- **Profundidade de aninhamento no máximo 8**, verificada numa varredura de
  bytes *antes* do cJSON. O esquema mais fundo tem 5 níveis. Sem isto, 200 bytes
  de `[` num tópico **retido** eram um interruptor remoto: o cJSON recursa uma
  moldura por nível, o handler roda na tarefa do esp-mqtt (6144 B de pilha, ~64
  B por moldura no xtensa), e o pânico leva a reinício → o broker reentrega a
  mensagem retida → laço até alguém limpar o tópico. O `CJSON_NESTING_LIMIT` do
  próprio cJSON é 1000, cerca de 15× tarde demais.
- `timezone_offset` tem de ter a forma `[+-]HH:MM` (ausente ou vazio mantém o
  default). Ele entra no cabeçalho canônico e o `ingestao/validador.py` **não
  confere formato nenhum** nos valores do cabeçalho — um `"BANANAS"` produzia um
  dia inteiro selado, e aceito, sem âncora de tempo.
- Todo número tem de ser finito (`1e999` é `inf`, e o cJSON aceita-o) e
  `cert_ver` tem gama: converter um double fora da gama do `int` é
  comportamento indefinido, e o valor vai para uma coluna da linha assinada.
- **O cliente MQTT tem de conseguir receber a configuração inteira num pedaço.**
  O buffer de entrada de omissão do esp-mqtt são 1024 B, e o primeiro pedaço
  carrega ~980 B de payload depois do tópico e dos cabeçalhos: quatro canais já
  chegam partidos em dois `MQTT_EVENT_DATA`, e nenhum pedaço é JSON válido. Daí
  `buffer.size = CONFIG_JSON_MAX + 512` (com `buffer.out_size` explícito, senão
  ele acompanha o `size`) **e** a guarda em `mqtt_cliente.c` que descarta com
  `ESP_LOGE` qualquer evento com `current_data_offset != 0` ou
  `data_len != total_data_len`. Sem a guarda o modo de falha é mudo: o coletor
  fica na configuração antiga para sempre, e uma config de bancada de 1–2 canais
  cabe num pedaço e funciona perfeitamente.
- **Nenhum getter devolve ponteiro para a configuração em vigor.** Ela é
  substituída por uma cópia de 4 968 B feita na tarefa do esp-mqtt; quem lesse
  por ponteiro apanharia, uma vez por muitas, meia tabela de canais velha e meia
  nova — leituras atribuídas ao sensor errado. `config_versao_aplicada()` e
  `config_copiar_vigente()` tomam um mutex. Quem precisa dos canais trabalha
  sobre um **instantâneo**, que é também o que o arquivo diário exige: o
  cabeçalho canônico é hasheado uma vez na criação e tem de continuar
  descrevendo o resto do dia.
- Persistência: o **JSON cru** vai para NVS (`"coletor"`/`"config"`). Cru e não
  a struct, porque no arranque seguinte ele volta a passar pela **mesma**
  validação; uma struct gravada seria relida sem crítica e mudaria de forma com
  o firmware. A versão não vai numa chave à parte: já está dentro do JSON, e um
  segundo lugar com o mesmo número é um lugar que pode discordar. Teto de 8 KB
  (`CONFIG_JSON_MAX`), medido contra o pior caso legítimo de 16 canais com
  todos os campos no comprimento máximo (~7,2 KB).
- Sem nada no NVS: `config_padrao_rdc15()` — expurgo 18–22 °C, preparo e
  esterilização 20–24 °C, pressão diferencial mínima 2,5 Pa, intervalo 60 s,
  N=3, margem 0. **Não inventa identidade**: os quatro ids ficam vazios, e um
  coletor nesse estado vigia e avisa mas **não sela arquivo assinado**
  (`config_identidade_completa()`).

**Atenção ao NVS:** o namespace `"coletor"` guarda também `ec_priv`, a chave
privada que não se recupera. Nenhum caminho deste módulo chama
`nvs_flash_erase` — NVS cheio falha alto e fica assim. Se o cadastro real se
aproximar do teto de 8 KB (12,5% da partição de 64 KB), mover a configuração
para partição própria **antes** do enrolment.

---

## 6. Decisões arquiteturais e armadilhas relevantes

Resumo do que molda o código hoje. Detalhe de cada uma em
[TODO.md](../TODO.md), [docs_sentinela/2-DESIGN.md](../docs_sentinela/2-DESIGN.md)
e [docs/ARMADILHAS-ESP32-LVGL.md](ARMADILHAS-ESP32-LVGL.md).

- **Coletor sob Hub Pi, não hub autônomo** (D1) — reverte a arquitetura
  anterior (RS-485 lido pelo Pi); autonomia exigiria SFTP+VPN+control-plane
  completos no firmware.
- **Pull, FTP read-only no coletor** (D2/D3) — o Pi puxa os arquivos;
  read-only para que um Pi comprometido não corrompa a prova no SD.
- **Selado + parcial, por extensão** (D4/D5) — dia em curso é `.parcial`,
  vira `.txt` por rename atômico ao selar; única forma do Pi distinguir
  aberto/fechado via `LIST` do FTP.
- **Chave em NVS + flash encryption + secure boot v2** (D7), não ATECC608A —
  a placa real não tem o chip que a spec original assumia.
- **`pioarduino` + `framework = espidf` + LVGL** (D9) — a plataforma oficial
  `espressif32` do PlatformIO está presa em IDF antigo, inadequado ao painel
  RGB e ao secure boot v2.
- **SD é arquivo permanente, não buffer** (D10) — rotação só acima de ~90%
  de ocupação, e só do dia mais antigo já confirmado baixado pelo Pi
  (confirmação MQTT tratada como advisória, nunca gatilho de apagar).
- **Tela não edita limiar nem calibração** (D11) — fonte de verdade é o
  Odoo; edição local criaria drift invisível.
- **Buzzer invertido** — DO0 do CH422G é open-drain: escrever 0 aciona,
  escrever 1 desliga. Corrigido em `src/aviso/buzzer.c`.
- **Partição de boot em 0x20000** — tabela default do IDF dava só 1 MiB ao
  app (estourado ao entrar o FatFS); `board_build.partitions` do PlatformIO
  só preenche `CONFIG_PARTITION_TABLE_CUSTOM_FILENAME`, não liga
  `CONFIG_PARTITION_TABLE_CUSTOM` (precisa estar em `sdkconfig.defaults`); e
  o uploader do `pioarduino` só reconhece a partição de app pelo subtipo
  `ota_0` — como esta tabela usa `factory` (sem OTA na v1), o upload gravava
  em 0x10000 por default. Corrigido por `scripts/corrige_offset_app.py`.
- **`sdkconfig.<env>` ignora `sdkconfig.defaults` assim que existe** —
  arquivo gerado, gitignored, persiste por máquina. Mordeu 3 vezes (PSRAM
  80 MHz, `FATFS_LFN_HEAP`, tabela de partições). Após mexer nos defaults:
  apagar `sdkconfig.coletor`, reconstruir, conferir
  `.pio/build/coletor/config/sdkconfig.h`.
- **`-Isrc` só em `[env:native]`** — em `[env]` propagaria para todas as
  unidades do ESP-IDF; `src/crypto/sha256.h` tapava o `crypto/sha256.h` do
  `wpa_supplicant`, quebrando `sae.c`. Lição institucionalizada: qualquer PR
  que crie subdiretório novo em `src/` roda `pio run -e coletor` antes de
  fechar, não só `pio test -e native`.
- **Cache de linha a 64 bytes** (`CONFIG_ESP32S3_DATA_CACHE_LINE_64B=y`) —
  resolveu escorregamento de imagem no painel RGB (bounce buffer prefere
  64B; sem bounce buffer seria 32B).
- **PSRAM a 80 MHz** — 40 MHz não tinha folga para o painel; a primeira
  carga real (12 tiles) disparava o interrupt watchdog.
- **FatFS com nomes longos** (`CONFIG_FATFS_LFN_HEAP=y`, `MAX_LFN=255`) —
  nomes do contrato (ex. `2026-07-27_HUB-A-COL-A_leituras.txt`) truncariam
  sem erro sob o default 8.3 do IDF.
- **`CONFIG_NEWLIB_NANO_FORMAT=n`** — o `%.4f` de `fmt_num.c` é contrato; o
  "nano format" da newlib mudaria os bytes emitidos, quebrando a cadeia de
  hash.
- **Console em USB Serial/JTAG** — GPIO43/44 (default de UART0) são o
  próprio barramento RS-485 nesta placa.
- **CS do SD só pelo dono do CH422G** (`ui_exio_sd_cs`) — o mesmo byte de
  I2C carrega DISP, `LCD_RST` e `TP_RST`; um segundo shadow do expansor
  apagaria a tela na primeira transação de SD.
- **Direção da violação de alarme tem uma única fonte** — o detector
  (`tipo_violacao`), nunca deduzida pela UI a partir dos limites.
- **Heartbeat/sondas por tempo, não por contagem de ciclos** — o ciclo de
  coleta não roda a 1 Hz de verdade (Modbus sem resposta espera timeout).
  Corrigido: a sonda do SD e o heartbeat MQTT medem ambos
  `esp_timer_get_time()`. O heartbeat contava 30 ciclos e saía a cada ~3 min;
  o design usa-o como prova de vida do coletor, e um sinal de vida três
  minutos atrasado é um sinal de vida que mente. Medido depois: 31 s.

---

## 7. Como compilar e testar

Ver [docs/BUILD.md](BUILD.md) para o ambiente completo. Resumo de comandos:

```sh
pio test -e native      # testes de host (contrato, medição, alarme, aviso)
pio run -e coletor       # build do firmware real (obrigatório após criar
                          # subdiretório novo em src/ — ver §6)
pio run -e coletor -t upload
```
