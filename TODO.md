# TODO — Firmware Coletor ESP32-S3-Touch-LCD-4.3B

Plano completo: [docs_sentinela/3-PLANO-IMPLEMENTACAO.md](docs_sentinela/3-PLANO-IMPLEMENTACAO.md)
Design: [docs_sentinela/2-DESIGN.md](docs_sentinela/2-DESIGN.md) · Handoff: [docs_sentinela/1-HANDOFF-LEIA-PRIMEIRO.md](docs_sentinela/1-HANDOFF-LEIA-PRIMEIRO.md)

## Em curso

### `ftpd.c`: RETR/LIST presos quando o CONTROLO morre a meio (2026-08-04)

Retomando o "cliente a desistir a meio de um RETR" que a T12 nunca tinha
testado (ver "O FTP para de transferir..." abaixo). Diagnosticado ontem a
noite: `comando_retr`/`comando_listar` so notam que o Hub sumiu quando o
`send` no socket de DADOS falha. Um par que continue a aceitar bytes
devagar no canal de dados, mesmo com o CONTROLO morto (RST ou FIN), prende
a sessao para sempre — e o `421` a quem chega a seguir deixa de ser
passageiro.

- [x] **Fix aplicado em `src/rede/ftpd.c`**: `ctrl_caiu()`. **Nao usa
  `select`** — a primeira versao usava (mesmo padrao do `drenar_extra`), e a
  bancada mostrou 500 chamadas seguidas sem UM evento sequer, mesmo muito
  depois do RST. A pista era falsa: o RST nunca tinha saido a serio (ver
  ferramenta de prova, abaixo) — mas a versao final ficou melhor mesmo assim,
  e sem depender de o `select` deste lwip propagar estado de ligacao morta.
  Poe o socket sem-bloqueio SO PARA A CHAMADA e pergunta directo por um
  `recv(MSG_PEEK)`: `EWOULDBLOCK` e vivo, `0` e FIN, outro erro (`ECONNRESET`)
  e a queda. Chamada a par do `drenar_extra()` nos dois loops de
  transferencia (RETR e LIST). Compila limpo (`pio run -e coletor`).
  **Ainda nao commitado.**
- [x] **Gravado nas duas placas** (2026-08-04): COM9 e COM3 (N4 fora durante
  a gravacao, reposto a seguir — precisou de tres tentativas por COM3 ter
  ficado presa a meio de duas gravacoes anteriores, resolvido so ao tirar o
  USB da tomada e repor, [[gravacao-interrompida-so-sai-com-tomada]]), as
  duas em `0x00020000`, hash verificado.
- [x] **Ferramenta de prova nova**: `tools/ftp_prova_ctrl_rst.py` — RETR de
  proposito, RST no controlo a meio (SO_LINGER a zero, sem QUIT), confere
  que o servidor fecha os dados poucos segundos depois (nao so no fim do
  ficheiro nem no timeout de inactividade de 60 s) e que uma ligacao nova
  logo a seguir leva `220`, nao `421`. **Armadilha propria encontrada e
  corrigida**: o `ftplib` guarda um `makefile()` sobre o MESMO socket
  (`f.file`, usado para ler as respostas de controlo) — o Python conta
  referencias por baixo, e fechar so `f.sock` NAO fecha o descritor a serio
  enquanto `f.file` continuar vivo. As duas primeiras rondas de teste
  "falharam" (2 MB entregues depois do "RST") porque nenhum RST tinha saido
  para a rede — nao era o firmware. So depois de fechar os dois (`f.file` E
  `f.sock`) e que a prova passou a valer alguma coisa.
- [x] **Confirmado em hardware** (2026-08-04), `192.168.0.197`
  (`COL-ESP32-01`, a da COM3 — confirmado pelo nome dos ficheiros e por
  `.parcial` de hoje com leituras `ok` reais, N4 ligado): `tools/ftp_prova_ctrl_rst.py`
  passa — dados fecham em 0.0 s depois do RST, sessao nova aceite em 0.0 s
  (antes: `421 Too many connections` preso).
- [ ] **A da COM9 (`COL-ESP32-02`) nao apareceu num varrimento a
  `192.168.0.0/24` porta 21**, antes nem depois de gravar. Gravada por USB na
  mesma (a gravacao nao precisa de rede); falta so confirmar que ela sobe
  Wi-Fi e correr a mesma prova.
- [ ] **O IP do coletor nao aparece em lado nenhum da interface** — nem na
  tela, nem em log facil de achar sem varrer a rede porta a porta. Vale um
  campo no `sentinela/status/coletor/<id>` (que ja e retido) ou na propria
  UI, para nao repetir este varrimento da proxima vez.

### T12 — Servidor FTP read-only (2026-07-31, ramo `feat/ftpd-read-only`)

Plano expandido em
[docs/superpowers/plans/2026-07-31-t12-ftp-read-only.md](docs/superpowers/plans/2026-07-31-t12-ftp-read-only.md).
O plano original (`3-PLANO-IMPLEMENTACAO.md:1606`) tem quatro passos e assume que
basta escrever o `ftpd.c`. Nao basta: o servidor e a **segunda tarefa a tocar no
cartao**, e o cartao so tinha um dono.

- [x] **T12.1** — barramento do SD serializado e segundo dono admitido
  (`d7c9958`, `6da765a`, `cce9243`). O CS vive atras do expansor I2C e e escrito
  a volta de CADA comando; o FatFs do IDF ja e reentrante, mas o
  `armazenamento_reavaliar()` fala sdmmc por FORA dele. A trava e **leaf**, so
  dentro do `transaccao_com_cs` — travar por fora invertia a ordem contra o
  mutex de volume do FatFs e dava AB-BA (medido: 10 s de paragem e uma linha
  perdida do arquivo por colisao, nao deadlock eterno, porque
  `CONFIG_FATFS_TIMEOUT_MS` = 10000). `armazenamento_ao_desmontar` passou a
  lista de 2.
- [x] **T12.2** — `ftpd_proto.{c,h}`: parser e resolucao de caminho em jaula, C
  puro, testado no host (`fdc5ada`, `be87e1c`). A jaula e **estrutural** —
  constroi o caminho a partir da raiz e nao compara prefixos, portanto
  `/sdcardX` nao existe como ataque.
- [x] **T12.3** — `ftpd.c`: sockets lwip, PASV, sessao unica, tarefa dedicada
  (`674e9b5`). Em correccao pela revisao.
- [x] **T12.4** — a tela grava a credencial FTP no NVS, com botao proprio
  ("Gravar FTP") e os dois campos obrigatorios; aviso "falta a T12" removido do
  `ui_config.c`, `MANUAL-USUARIO.md` e `UI.md` corrigidos.
- [ ] **T12.5 — BLOQUEADA POR FALTA DE MEMORIA INTERNA, e este e agora o
  problema principal do projecto (bancada 2026-07-31).** O protocolo passou:
  autenticacao (`530` com senha errada), `LIST`/`NLST`, `SIZE`, `421` na segunda
  ligacao, e o `425` ao fim de 20 s quando ninguem liga o canal de dados. **O
  `RETR` nao entrega:** o servidor responde `150` com o tamanho certo, o `send`
  do lwip aceita todos os bytes, responde `226` — e o cliente recebe ZERO.
  Reproduzido com `ftplib`, com `curl` no Windows e com `curl` no Pi.

  **Causa medida, e nao e do FTP:**
  ```
  batimento: heap int 4763 (min 1955), DMA 1103 (min 91)
  batimento: heap int 2359 (min 23),   DMA 567  (min 19)
  E dma_utils: esp_dma_capable_malloc(181): Not enough heap memory
  E diskio_sdmmc: sdmmc_read_blocks failed (0x101)
  E arquivo: nao consegui reparar ..._alarmes.parcial
  W coleta: arquivo do dia fechado sem selar
  ```
  Com 19 bytes de minimo em memoria capaz de DMA, o driver do cartao nao aloca
  o buffer de sector: **o cartao deixa de ler, o arquivo do dia deixa de abrir,
  o Wi-Fi cai (`wifi:m f null`, `motivo 2`) e o MQTT diz `Host is unreachable`.**
  Tudo o que parecia bug do FTP e o mesmo sintoma. E a armadilha que o
  FITADIGITAL ja tinha registado: heap interna esfomeada poe o Wi-Fi em ciclo.

  **O que o FTP acrescentou ao orcamento:** tarefa de 8192 B (RAM interna, e a
  marca de agua medida diz que so usa ~3,9 kB — sobram ~4 kB para cortar),
  `s_bloco` de 4096 B, `s_caminho` 416 B, `s_linha_lst` 480 B, mais o que o lwip
  gasta por ligacao e os PCB em TIME_WAIT (`TCP_MSL` 60 s, `MAX_ACTIVE_TCP` 16).

  **Caminhos a avaliar, do mais barato ao mais estrutural:**
  1. `CONFIG_SPIRAM_TRY_ALLOCATE_WIFI_LWIP=y` — manda buffers do Wi-Fi/lwip para
     a PSRAM. E o remedio classico e nao mexe em codigo. **Cuidado com a
     armadilha do `sdkconfig.coletor`: apagar e reconstruir, e conferir no
     ficheiro GERADO.**
  2. Baixar a pilha do ftpd de 8192 para ~5120 (medido: 4284 B livres no pior
     caso) e o `BLOCO` de 4096 para 1440 (um MSS).
  3. Rever `LWIP_MAX_SOCKETS`/`TCP_SND_BUF`/`TCP_MSL` — 10 sockets e 5760 B de
     buffer por ligacao saem todos da interna.
  4. Se nada chegar: o modelo do FITADIGITAL (uma tarefa dona do cartao com fila
     de pedidos) poupa uma pilha inteira de FatFs+SPI, que e o unico ganho de
     memoria estrutural que sobra.

  **Antes de qualquer conclusao nova, medir:** o batimento da coleta passou a
  imprimir heap interna e DMA, com minimos. E esse o instrumento.

- [ ] **T12.5 — o resto da verificacao, depois de a memoria estar resolvida.**
  **Ferramenta pronta:**
  `python tools/ftp_prova.py <ip> --senha <senha> --guardar ./baixados` corre as
  cinco provas (credencial errada recusada, `.parcial` visivel na listagem,
  SIZE a bater com o RETR byte a byte, os sete comandos de escrita a darem 550,
  e a segunda ligacao a levar 421). O que falta e so o que a ferramenta nao
  pode fazer sozinha: gravar a credencial pelo painel e reiniciar, tirar o
  cartao a MEIO de um RETR (tem de dar `426` e a placa nao pode reiniciar),
  confirmar que o `seq` do arquivo nao ganha buracos durante uma descarga
  grande, ler a linha `pilha livre` que a sessao imprime no fim (a pilha de
  8192 e HERDADA da coleta, nao medida para esta tarefa), e passar o que
  baixou pelo `ingestao/validador.py` do hub.

**`-fsanitize=address` passou a estar ligado no `env:native`** (`platformio.ini`),
e nao so para o FTP: a suite inteira corre com ele, custo medido ~0,1 s por
modulo, e o build do alvo nao e tocado. Entrou porque 43 testes verdes estavam
a passar por cima de um `stack-buffer-overflow` — o "teste verde pode nao
conseguir falhar" outra vez, agora com ferramenta em vez de disciplina. Tirar e
uma linha, e o proprio `platformio.ini` diz como.

## Onde isto está

**O coletor produz prova.** A cadeia inteira está ligada ao laço de produção e
verificada contra o `ingestao/validador.py` real:
**RS-485 → escala/calibração → detector → vidro, MQTT e ARQUIVO DIÁRIO ASSINADO.**

2026-07-30, placa `COL-ESP32-02` (COM9), config v8 descida por MQTT retido, dia
`2026-07-30` selado pelo próprio laço e levado ao hub:

```
--- leituras ---  status_validacao: valido   motivo: None   total_linhas: 318
--- alarmes  ---  status_validacao: valido   motivo: None   total_linhas: 0
```

Repetido depois das correccoes da revisao, com a config v10 e um ficheiro novo:

```
--- arquivo2.txt ---  status_validacao: valido   motivo: None   total_linhas: 32
--- alarmes2.txt ---  status_validacao: valido   motivo: None   total_linhas: 0
```

Os ids, os canais e os limiares vêm agora do cadastro (`config_copiar_vigente`),
não de tabela nenhuma no código. Já não há valores inventados em `coleta.c`.

**O que o laço ainda não prova é um VALOR:** o RS-485 da COM9 não tem
dispositivo, portanto as 318 linhas são todas `sensor_offline`. O caminho está
provado ponta a ponta; o número lá dentro é que ainda não veio de um transdutor.
Repetir na `COL-ESP32-01` (COM3, com o N4AIB16) quando ela puder ser gravada.

### Armadilha recorrente: `sdkconfig.coletor` ignora o `sdkconfig.defaults`
O ficheiro gerado **persiste** e não reflecte alterações posteriores aos defaults.
Mordeu três vezes: PSRAM a 80 MHz, `FATFS_LFN_HEAP`, e a tabela de partições.
Depois de mexer no `sdkconfig.defaults`, **apagar `sdkconfig.coletor` e reconstruir**,
e confirmar o valor no ficheiro gerado — nunca no defaults.

**Porque é que a tabela de partições mordeu tantas vezes (resolvido 2026-07-28):**
o `board_build.partitions = partitions.csv` do `platformio.ini` preenche o
`CONFIG_PARTITION_TABLE_CUSTOM_FILENAME` mas **não liga** o
`CONFIG_PARTITION_TABLE_CUSTOM`. O nome certo estava lá, a tabela não estava
seleccionada, e o IDF usava a `singleapp` de 1 MiB. Quem o fez funcionar ligou-o
à mão por `menuconfig`, ou seja dentro do `sdkconfig.coletor` — que é
*gitignored*, portanto a correcção desaparecia a cada máquina nova. Agora está
no `sdkconfig.defaults`, versionada.

### ~~`pio run -t upload` grava no offset errado~~ — resolvido 2026-07-29
**Sintoma que era:** a placa arrancava em ciclo com `E boot: No bootable app
partitions in the partition table`, e o upload dizia `Hash of data verified` na
mesma — porque escreveu bem no sítio errado.

**Causa:** o builder da plataforma só reconhece a partição de aplicação quando o
**subtipo** é `ota_0`. Está nos dois caminhos, com a mesma forma:
`builder/main.py:200` e `builder/frameworks/espidf.py:2327`.
```python
if partition["subtype"] == "ota_0":
    app_offset = next_offset
```
A nossa tabela não tem OTA (o design põe OTA fora da v1), portanto a app é
`factory` e nenhum dos dois ramos dispara. O `app_offset` fica no default de
`0x10000` enquanto a `factory` vive em `0x20000`. Devia olhar para o **tipo**,
não para o subtipo.

**Correcção:** `scripts/corrige_offset_app.py`, `post:` no `extra_scripts`. Lê o
offset da primeira partição de tipo `app` da própria tabela.

**Mexer só no `ESP32_APP_OFFSET` não chega, e isto foi medido:** com o
`env.Replace` sozinho o upload continuou a escrever em `0x10000`. O
`INTEGRATION_EXTRA_DATA` guarda o valor errado (`espidf.py:2337`) e o
`main.py:380` volta a lê-lo de lá, portanto a variável é reposta depois de lhe
tocarmos. O script mexe também no `UPLOADCMD`, que é o último sítio antes do
esptool.

**Verificado no hardware:** `Wrote 1706416 bytes ... at 0x00020000`, placa
arranca, WiFi liga, hora por NTP, painel a 39 Hz com desvio ±1. Continuar a
conferir a linha `Wrote ... at 0x...` — é a única prova de que foi para a
partição certa, e é o que faltava fazer da primeira vez.

Quando a plataforma passar a olhar para o tipo, apagar o script — ele próprio
avisa, imprimindo "a plataforma foi corrigida" se encontrar o valor já certo.

## Pendente

### O dia selado para o coletor mudo, e ninguem soube (2026-08-01)

Apanhado ao olhar o soak da noite. A placa passou **9 h 41 min sem gravar uma
linha no cartao** e o unico sinal disso foi um WARN no serial, uma vez.

O que aconteceu, na ordem: o dia `2026-08-01` foi selado as 03:28 (104 linhas,
todas `sensor_offline`, do teste da T17); a placa reiniciou as 03:28:57 com o
mesmo dia no relogio; o `arquivo_abrir` devolveu `ARQUIVO_JA_SELADO`
(`src/armazenamento/arquivo.c:313-319`), o `coleta.c:381-385` carimbou
`s_dia_recusado` — e ate a meia-noite nao se tenta mais nada. A recusa esta
CERTA: um dia selado nao se reabre. O que falta e o barulho.

Entretanto a coleta continuou perfeita para todos os outros lados: MQTT a
publicar `ok` de 5 em 5 s com valor real do N4 (71,9 C / 5,14 Pa), estado
`online`, RSSI -52. Um Hub a olhar so para o MQTT via um coletor saudavel.
**Sao ~14 000 leituras que existiram e nao ficaram em lado nenhum** — o MQTT de
telemetria nao e retido. (O numero final foi **~15 000**: a placa so voltou a
gravar na virada da meia-noite, 20 h 40 min depois.)

- [x] **A causa esta corrigida e fundida em `f27ff2a` (2026-08-02).** Um dia
  selado, ou largado por falha de gravacao, passa a abrir uma **parte nova
  encadeada** do mesmo dia em vez de calar o coletor. O `s_dia_recusado` deixou
  de existir. Provado na COL-ESP32-02: arranca com o dia ja selado e continua a
  gravar em `seq=3329` — `docs/provas/2026-08-02-partes-encadeadas/`.
  Desenho em `docs/superpowers/specs/2026-08-01-toda-medida-tem-destino-design.md`,
  plano em `docs/superpowers/plans/2026-08-01-partes-encadeadas-do-dia.md`.
  **O que continua em aberto e a OBSERVABILIDADE**, abaixo: a placa deixou de
  emudecer, mas ainda nao sabe dizer que emudeceu.

- [ ] **Levar "nao estou a gravar" ate fora da placa.** Um campo no
  `sentinela/status/coletor/<id>` (que ja e retido) do genero
  `"gravando": false` + motivo. E o unico caminho que chega ao Hub sem cabo.
- [ ] **E ate ao operador.** Faixa/estado na UI enquanto durar, pela mesma razao
  que o cartao fora ja pinta a barra.
- [ ] Decidir o que fazer com as leituras do resto do dia: hoje evaporam. Uma
  saida barata e um `<dia>_leituras.txt.pos-selagem` que o validador ignora mas
  que ao menos guarda o que se mediu.
- [ ] **O teto de 99 partes reintroduz este mesmo defeito.** `ARQUIVO_PARTES_MAX`
  (`src/armazenamento/arquivo.c:37`) faz o `montar_caminhos` recusar a parte 100 e
  a Task 4 trata isso como erro de abertura. Um reboot em ciclo com o dia ja
  selado gasta uma parte por arranque: a partir da 99a o coletor volta a ficar
  mudo ate a meia-noite. Sem codigo agora — entra no mesmo aviso de
  `"gravando": false`, que e o que faz o caso deixar de ser silencioso.

### O FTP para de transferir com o coletor de pe, e o MQTT cai junto (2026-08-02)

Apanhado ao tentar puxar o arquivo do dia com **6,2 MB** no soak de 37 h da
`COL-ESP32-01`. A coleta nao foi afectada em momento nenhum — o que degradou foi
tudo o que precisa de uma ligacao de DADOS.

O que se mediu, por ordem:

| tentativa | resultado |
|---|---|
| `RETR` do `.parcial` de 6,2 MB | timeout, duas vezes |
| `RETR` de 590 B, tres seguidos na mesma sessao | **OK**, ~1,2 s cada |
| `RETR` de 30 KB e de 935 B, sessao nova | timeout **os dois** |
| ligacao de controlo (porta 21, banner 220) | **sempre OK** |
| `LIST` | falhou durante ~8 min, voltou a 6,5 s |
| MQTT | caiu (LWT `offline`), voltou sozinho ~6 min depois |
| uptime | **135 814 s = 37 h 43 min, sem um unico reinicio** |
| arquivo do dia | continuou a crescer o tempo todo (6 153 378 -> 6 283 432 B) |

**A ligacao de controlo nunca falha; a de dados falha sempre.** E o padrao de
falta de heap capaz de DMA descrito na `MEMORY.md` — "quando acaba, falha
disfarcada de cartao, Wi-Fi e MQTT" — e a mesma familia de sintoma que a T12 ja
custou um dia a diagnosticar, quando 96 KB do pool do LVGL viviam em DRAM
interna.

- [ ] **Descobrir se um `RETR` abortado pelo CLIENTE liberta o que alocou.** A
  T12 testou o cartao a sair a meio de um `RETR`; **nao testou o cliente a
  desistir**. Os dois timeouts de 6 MB foram exactamente isso, e a degradacao
  comeca a seguir a eles. Um Hub em Wi-Fi mau aborta transferencias como rotina:
  se cada aborto vazar, a T18 traz este defeito para producao.
- [ ] **Medir a heap durante uma transferencia grande**, e nao so em repouso. O
  batimento de 2026-08-01 media 73 kB livres com o FTP **parado**.
- [x] **Este e o caso que torna urgente por `heap int min` e `DMA min` no status
  retido do MQTT** (item ja aberto acima). Nao consegui o numero: o serial da
  COM3 esta mudo pela armadilha do CDC e reiniciar a placa matava as 37 h de
  soak. Com a heap no MQTT, a resposta era imediata e sem cabo.
  **O instrumento existe desde 2026-08-02**; falta o proximo soak usa-lo.

**A placa PENDUROU as 18:45:29, depois de ~38 h de uptime. Provado.**

O Afonso encontrou **a tela travada**, reiniciou, e tudo voltou. O arquivo do dia,
baixado a seguir, da a hora ao segundo:

```
24 696 linhas, TODAS `ok`, de 00:00:05 a 19:14:39
BURACOS > 30 s: exactamente 1
  18:45:29 -> 19:13:39  = 28,2 min   (seq 24671 -> 24673)
```

E o teste que separa "placa" de "rede", feito com a placa recem-arrancada:
**o mesmo `RETR` de 6,85 MB que falhou duas vezes as 37 h completou em 80 s, a
83 KB/s.** Nao e a rede, nao e o tamanho do arquivo, nao e o Wi-Fi da casa.

**A ordem em que as coisas morreram e a parte mais util deste registro:**

| hora | uptime | o que caiu |
|---|---|---|
| 16:52 | ~37,0 h | `RETR` de 6 MB comeca a falhar |
| 16:57 | | `RETR` de 590 B ainda passa, tres seguidos |
| 17:04 | ~37,2 h | MQTT cai (LWT `offline`) |
| 17:13 | | `LIST` passa em 6,5 s, `RETR` falha |
| ~17:45 | ~37,9 h | ligacao de CONTROLO deixa de aceitar |
| **18:45:29** | **~38,8 h** | **a coleta para. Tela congelada.** |
| 19:13:39 | | reinicio do Afonso; tudo volta |

**A coleta sobreviveu a rede por quase duas horas**, sem perder uma linha —
porque escreve por descritores ja abertos e buffers estaticos, enquanto a pilha
de rede aloca a cada pacote. E o mesmo perfil de um recurso a esgotar-se: quem
aloca com frequencia morre primeiro.

**Hipotese ELIMINADA por medicao:** o caminho de reconexao do MQTT **nao vaza**.
Com o broker fora do ar, 11 batimentos em 306 s e **14 tentativas falhadas**
deixaram o `min` da heap interna em **68483 B, sem variar um byte**. O que varia
sao 112 B transitorios que voltam. Nao e ai.

- [ ] **A causa raiz continua por achar. A instrumentacao, essa, ja nao falta**
  (2026-08-02): `heap_int_min_b` e `heap_dma_min_b` no status retido do MQTT
  **e** a linha de 5 em 5 minutos no `eventos.log` com os quatro numeros. As
  duas saidas existem porque falham em situacoes diferentes — no incidente o
  MQTT calou-se as 17:04 e o cartao aceitou linhas ate as 18:45. O que falta
  agora e correr o soak e ler a curva.
- [x] **O watchdog da T15 transforma isto de "congelou por horas" em "reiniciou"**
  (2026-08-02). `CONFIG_ESP_TASK_WDT_PANIC=y` e `TIMEOUT_S=60`, no
  `sdkconfig.defaults` (versionado) com a conta inteira em comentario.
  Inscritas por `esp_task_wdt_add`: a **coleta** (produz a prova; cadencia de
  1 s) e a **lvgl** (unica que pode morrer sem levar a coleta atras — a tela
  congelada que o Afonso encontrou). **NAO inscrita: a `ftpd`** — um `RETR` de
  7 MB corre 80 s medidos num laco sem cadencia propria, e inscreve-la era
  programar o reboot a meio da entrega da prova.

  **O numero (60 s) e o que este item tem de perigoso.** Piso: 21 s, o maior
  bloqueio LEGITIMO ja medido no laco (2026-08-02, 16:30-17:30, contra 5,00 s de
  mediana no resto do dia — e recuperou sozinho sem perder uma linha). Causa:
  `CONFIG_FATFS_TIMEOUT_MS`=10000, uma ou duas expiracoes do mutex de volume com
  dois donos do cartao. 60 s = 6 x esse timeout, **39 s de folga (2,9x)** sobre o
  pior caso medido. **Nao baixar sem repetir a medicao da cadencia com o FTP a
  servir um RETR grande em simultaneo.**

  Prova no ARTEFATO, nao no menuconfig: `.pio/build/coletor/config/sdkconfig.h`
  da `CONFIG_ESP_TASK_WDT_PANIC 1` / `TIMEOUT_S 60`, e o
  `esp_task_wdt_config_t` que o `main_task` passa ao `esp_task_wdt_init` esta em
  rodata `0x3c187b04` do `firmware.elf`: `60 ea 00 00` = 60000 ms e
  `01 00 00 00` = `trigger_panic`. A armadilha do `sdkconfig.coletor` foi tratada
  apagando-o e reconstruindo — o `diff` contra o anterior da EXATAMENTE as quatro
  linhas do WDT e mais nada, o que tambem prova que nao havia nada de
  nao-versionado la dentro.

  **FALTA GRAVAR.** Nenhuma placa foi tocada (COM3 em soak, COM9 em producao).
  Ate gravar, isto e um binario, nao um comportamento.

- [ ] **Sem particao de coredump, o watchdog APAGA a prova que ele proprio
  provoca.** A causa raiz do congelamento continua desconhecida; a partir de
  agora a placa reinicia em 60 s e leva com ela o estado das tarefas no instante
  da falha. Avaliado e NAO feito (nao se mexe em tabela de particoes sem o
  Afonso): a flash e de **16 MB** e as particoes acabam em `0x420000`, portanto
  ha **~11,9 MB livres** — uma `coredump` de 64 kB entra DEPOIS da `factory`, sem
  mover `nvs` (0x9000) nem `phy_init` nem `factory` um unico byte. Risco para a
  chave EC: **nenhum por construcao**, exatamente porque nada se move; o risco
  que sobra e o de sempre, alguem correr `esptool erase_flash` a mao.
  Hoje: `CONFIG_ESP_COREDUMP_ENABLE_TO_NONE=1`.

**Nota separada:** o Pi (`.211`) caiu no meio disto e **continua fora** mesmo com
o coletor de volta. E outro problema, nao este.

---

*O que se segue foi escrito ANTES das medicoes acima e esta parcialmente errado.
Fica por honestidade do registro: a leitura de "a rede caiu" era plausivel com os
dados que eu tinha, e o `RETR` de 80 s na placa fresca desmentiu-a.*

**CORRECCAO (que por sua vez foi corrigida acima):**

Ao investigar a fundo, a rede caiu por completo — e nao so a do coletor. Uma
varredura de todo o `192.168.0.0/24` nao encontrou **nenhum** servidor FTP,
**nenhum** broker MQTT e **nenhum** SSH, enquanto nove outros hosts continuavam a
responder a ICMP e o gateway respondia em 1 ms. **O Pi (`.211`) desapareceu
junto com o coletor (`.197`)** — SSH e MQTT, os dois. Dois aparelhos ao mesmo
tempo nao e defeito de firmware de um deles.

E o RSSI vinha a piorar: **-52 dBm** em 2026-08-01, **-67** ao meio da tarde
de 02, e a queda do MQTT logo a seguir.

Com isso, a ordem em que as coisas falharam deixa de apontar para heap e passa a
descrever um **link de radio a degradar-se**, que e exactamente a ordem esperada:

| o que falha primeiro | porque |
|---|---|
| `RETR` de 6,2 MB | precisa de debito sustentado por minutos |
| `RETR` de 30 KB e 935 B | ja falha quando a perda sobe |
| `LIST` (6,5 s, lento) | poucos pacotes, sobrevive com retransmissao |
| ligacao de controlo | dois pacotes, e a ultima a cair |
| tudo, incluindo o Pi | o segmento foi-se |

- [ ] **Refazer a medicao com a rede sa antes de acusar o FTP de o que quer que
  seja.** O procedimento: confirmar o Pi acessivel por SSH, confirmar RSSI
  melhor que -60, e so entao tentar o `RETR` grande. Se falhar com o link bom,
  ai sim ha defeito no servidor.
- [ ] O que **continua** a valer independentemente disto: a T12 nunca testou
  **o cliente a desistir a meio de um `RETR`** (testou o cartao a sair), e a
  heap so existe no serial. As duas coisas continuam abertas.

**Licao de metodo, e a mais cara do dia:** escrevi a entrada acima a acusar o
servidor FTP com o coletor ainda em pe, sem ter verificado se o OUTRO aparelho da
bancada estava acessivel. Um unico `ssh hub` no inicio teria mudado o
diagnostico inteiro. Ver [[confirmar-a-rede-antes-de-culpar-o-firmware]].

### Apanhado na revisao da Task 4 — partes encadeadas (2026-08-02)

Nao bloqueia nada e nao se corrigiu agora, mas corrompe **a tecnica em que este
projeto mais se apoia**: a ronda de mutacao.

- [ ] **No Windows, `remove()` de um arquivo com descritor aberto falha em
  SILENCIO, e a falha aparece no teste errado.** Um teste que rebente antes do
  seu `arquivo_fechar` deixa o descritor aberto — o `TEST_ASSERT` do Unity faz
  `longjmp` para fora da funcao — e entao o `remove` do `tearDown` e o do `setUp`
  seguinte falham calados. **O teste seguinte le os bytes do anterior.** Em ronda
  de mutacao falhar e o NORMAL, portanto a cascata dispara sempre e faz
  mis-atribuir qual teste matou qual mutante — que e precisamente o numero que a
  ronda existe para produzir.

  O cabecalho do `test/test_arquivo_cauda/test_cauda.c` ainda promete *"AO
  CONTRARIO da test_target_arquivo, estes testes sao INDEPENDENTES"*, pelo
  `setUp` que limpa o diretorio — promessa que so vale enquanto todos passam,
  que e justamente quando nao e precisa.

  Saida provavel: fechar os descritores no `tearDown` (guardar os `arquivo_t`
  vivos num estatico do teste), ou conferir o retorno do `remove` no `setUp` e
  falhar alto em vez de seguir. Enquanto nao se fizer: **desconfiar da primeira
  falha em cascata de uma ronda de mutacao no Windows** e re-correr o teste
  suspeito sozinho (`pio test -e native -f <suite>`) antes de acreditar nele.

### Nada do coletor chega ao Hub, e nada do Hub chega ao server (2026-08-01)

Verificado por `ssh hub` em 2026-08-01 13:50. Nao e uma falha nova — e o
caminho todo por ligar. O coletor grava (quando grava) e fica com o arquivo.

- [ ] **O Hub nao puxa do coletor.** `hub/coletores_externos.py` nao existe no
  `~/odoo_sentinela`. O `~/sentinela-hub/dados/` so tem `COL-RS485-BUS0` — o
  coletor RS-485 do proprio Pi — e nada de `COL-ESP32-01`. Ja ha FTP do lado da
  placa (T12) desde ontem; falta o cliente. Encosta na T18.
- [ ] **O Hub nao esta a correr.** Nenhum processo `main.py`; so `mosquitto` e o
  `lsyncd`. O `hub_live.log` parou em 2026-07-30 06:05 e o
  `dados/COL-RS485-BUS0/_enviados.json` em 2026-07-30 00:01 — o ultimo envio
  SFTP foi a 30 de julho. Destino configurado: `192.168.0.204:2022`,
  `sentinela-config-svc`, `/uploads`.
- [ ] **O `lsyncd-rpisentinela` esta em ciclo de arranque: `NRestarts=17890`.**
  `server_dev_local` nao resolve (`Name or service not known`), portanto o rsync
  morre com 255 de 5 em 5 s desde 21 de julho. E mesmo curado o nome, sincroniza
  `/home/fitadigital/rpi_sentinela/` — que tem **dois arquivos vazios de teste**
  e nao e onde o Hub grava (`~/sentinela-hub/dados/`). Aponta para o lugar
  errado. O `/etc/lsyncd/lsyncd.conf.lua` antigo, com `/home/pi/.ssh/` e
  `server_dev`, ainda esta la ao lado a confundir quem for ler.

### A heap so existe no serial (2026-08-01) — RESOLVIDO em 2026-08-02

- [x] **Por `heap int min` e `DMA min` no payload de status do MQTT.** O
  batimento do `coleta.c:709-715` mede as duas grandezas certas — e as duas que,
  quando acabam, dao "cartao que nao le" e "Wi-Fi que cai" — mas so as escreve
  no `ESP_LOGI`. Resultado pratico: uma noite inteira de soak e nao ha como
  saber se o minimo desceu, sem ligar o cabo e reiniciar a prova. Duas linhas no
  `mqtt_payload.c` e o soak passa a ser observavel a distancia.

  **Feito em 2026-08-02**, e com a segunda saida junto: `heap_int_min_b` e
  `heap_dma_min_b` no status retido, e uma linha de 5 em 5 minutos no
  `eventos.log` com os quatro numeros, que e a que sobrevive quando a rede
  morre primeiro — a ordem exata deste incidente.

### `arranques.txt` nao serve de historico (2026-08-01)

- [x] **Carimbar o arranque com hora e motivo do reset** — FEITO 2026-08-02. A
  linha passou a ser `<hora ou uptime=Nms> | coletor arrancou | reset=TASK_WDT(6)`,
  com o separador ` | ` do `eventos.log` e o vocabulario do `prev_reset=POWERON(1)`
  do FITADIGITAL. Depois de um reboot pelo watchdog o cartao **diz** TASK_WDT em
  vez de deixar silencio.
  O nome sai do `motivo_reset_nome()` (`src/app/motivo_reset.c`), C puro e
  testado no host (`test_motivo_reset`, 5 casos) — recebe `int` em vez de
  `esp_reset_reason_t` so para nao arrastar o IDF e poder correr no `env:native`.
  **A HORA quase nunca vai la estar, e esta certo:** a escrita corre antes do
  `wifi_iniciar()`/`relogio_iniciar()`, esta placa nao tem RTC com bateria e o
  NTP e assincrono — cai sempre no `uptime=`, que e o mesmo `ms=684` do
  `boot.log` do projeto irmao. O numero do motivo vai ao lado do nome
  (`?(37)` se o IDF alargar o enum) porque sem ele um motivo novo era
  indiagnosticavel a partir do cartao.

### Tres carimbos de tempo no mesmo cartao, em dois fusos (2026-08-03)

- [ ] **O `arranques.txt` carimba em UTC; o `eventos.log` e os arquivos de prova
  carimbam em -03:00.** Medido no mesmo cartao, com minutos de diferenca:
  ```
  arranques.txt   2026-08-03T04:30:49+00:00 | coletor arrancou | reset=USB(11)
  eventos.log     2026-08-03T01:31:56-03:00 | heap int 69227 (min 66059), ...
  ```
  Sao o MESMO instante. A causa e conhecida e defensavel: o `arranques.txt`
  escreve-se no arranque, **antes** de a config com o `timezone_offset` chegar
  por MQTT retido — nao ha fuso para aplicar ainda. Mas quem alinhar os tres
  arquivos para reconstruir um incidente vai ver 3 h de salto onde nao houve
  nenhum, que foi exactamente o tipo de confusao que custou caro em 2026-08-02.
  Decidir uma das duas: carimbar tudo em UTC com `Z` explicito, ou o arranque
  esperar pela config. A primeira e mais honesta — no arranque nao se SABE o
  fuso, e fingir que se sabe e pior do que dizer UTC.

### `mtime` do FAT: dois arquivos do mesmo minuto com 3 h de diferenca (2026-08-01)

- [ ] **Perceber em que fuso o cartao carimba.** No LIST do FTP, o
  `arranques.txt` (escrito as 03:28:57 local) aparece com `Aug 01 06:28` — UTC —
  e o `..._leituras.txt`, selado as 03:28:23 local, aparece com `Aug 01 03:28` —
  local. Os dois foram escritos no mesmo minuto. Encosta na T18: se o Hub vier a
  usar o `MDTM`/`LIST` para decidir o que ja baixou, um carimbo que troca de
  fuso conforme o caminho de escrita da-lhe a idade errada.

### Casas decimais por sensor, e o registo e o MQTT a discordarem (2026-07-31)

- [ ] **Pedido do Afonso: `casas_decimais` na config do sensor, e acabar com a
  discordancia entre o que se grava e o que se publica.** Medido na bancada com
  o N4 real: a mesma leitura sai `26.04986966` no MQTT e `25.9703` no arquivo.
  Nao e defeito — sao dois formatadores, o `fmt_valor` do contrato apara a
  quatro casas e o payload MQTT nao apara nada — mas um auditor que ponha os
  dois lado a lado ve numeros diferentes para a mesma leitura, e a explicacao
  "e outro formatador" nao serve num dossie regulatorio.

  **Duas partes, e a segunda e a maior:**

  1. *Alinhar o MQTT ao arquivo.* Passar o payload a usar o mesmo `fmt_valor`.
     E a parte pequena e resolve a discordancia sozinha, mesmo sem a parte 2.
     O arquivo e a prova; o MQTT deve dizer o mesmo que a prova diz, nao mais.

  2. *`casas_decimais` por canal na config.* Um sensor de temperatura com
     0,1 °C de resolucao a publicar `26.04986966` esta a inventar sete digitos
     que o transdutor nao tem — e a assina-los. **Isto e a razao regulatoria
     do pedido, nao a cosmetica:** um valor selado com mais precisao do que o
     instrumento entrega e uma afirmacao falsa dentro de um documento
     assinado.

  **O que decidir antes de escrever codigo, porque mexe no contrato:**

  - O `fmt_valor` produz os bytes que vao para dentro do hash. Tornar as casas
    configuraveis nao parte nada por si — a cadeia e sempre sobre o texto que
    o proprio firmware escreveu — mas **o `contrato/formato.py` do servidor nao
    tem conceito de casas decimais** (usa `str(valor)`). Enquanto o Hub Pi
    tambem gravar arquivos, a mesma leitura fisica passa a dar texto diferente
    conforme quem a gravou. Nao invalida nada; e uma divergencia entre
    coletores que alguem vai notar. Alargar os dois lados juntos, ou assumir a
    divergencia por escrito.
  - `casas_decimais` chega pela config, ou seja pela fronteira de confianca:
    validar o intervalo (0..6 e o razoavel) no `config_agente.c`, como ja se
    faz ao `cert_ver` e ao `intervalo_leitura_s`.
  - Onde arredondar: no `fmt_valor` ou antes dele, no valor? Arredondar o
    `double` e depois formatar da o mesmo texto e mantem o `fmt_valor` como
    esta — que e a opcao que nao mexe numa funcao ja congelada e testada.
  - Do lado do Odoo o campo tem de nascer no cadastro do sensor e sair no
    `api/config_publisher.py`, senao o firmware valida um campo que ninguem
    envia.

### Medir a deriva REAL do RTC PCF85063 desta placa (2026-08-01)

- [ ] **Deixar a placa rodando alguns dias comparando o RTC com o NTP, e anotar
  a deriva em ppm e em segundos/dia.** O limiar de "hora nao confiavel" foi
  decidido em **±1 minuto de erro** (decisao do Afonso, 2026-08-01), e quantos
  dias isso da depende inteiramente da deriva:
  - ±20 ppm (tipico do datasheet) = 1,7 s/dia -> **~35 dias** sem sincronizar
  - ±100 ppm (caso ruim: cristal pior, camara fria) = 8,6 s/dia -> **~7 dias**
  Enquanto o numero nao for medido, **adotar 7 dias**, que e o conservador.
  Medir e o mesmo principio que ja foi aplicado a pilha das tarefas e a heap
  interna: numero do datasheet serve para dimensionar, numero medido serve para
  decidir. O PCF85063 tem registro de offset — se a deriva for consistente, da
  para calibrar em vez de so encurtar o prazo.
  Nota: a camara fria muda a temperatura do cristal, portanto uma medicao so na
  bancada a 25 C e um limite OTIMISTA. Vale repetir a medicao no destino, ou
  assumir a folga.

### Apanhado a tirar o cartao a meio de um RETR (2026-07-31)

- [ ] **`spi_bus_initialize(814): SPI bus already initialized` a cada tentativa
  de remontagem.** O `armazenamento_reavaliar` desmonta com
  `esp_vfs_fat_sdcard_unmount` mas **nao liberta o barramento SPI**, portanto a
  montagem seguinte volta a chamar `spi_bus_initialize` e leva `ESP_ERR_INVALID_STATE`.
  **Nao e fatal** — provado na bancada: o cartao voltou, montou, e o dia reabriu
  em `seq=595`. E ruido, mas e ruido de nivel ERROR no caminho da prova, repetido
  a cada sonda de 5 s enquanto o cartao estiver fora. Um log que grita sem haver
  fogo treina quem o le a ignora-lo. Ou libertar o barramento na desmontagem, ou
  tratar `ESP_ERR_INVALID_STATE` como "ja estava, segue" e nao o registar.

- [x] **A remocao a meio de um RETR esta PROVADA em hardware** (2026-07-31):
  `sd: cartao deixou de responder ??? desmontado`, `ftpd: cartao removido a meio
  de uma transferencia`, o cliente parou com `transfer closed with 1324020 bytes
  remaining` depois de 290 816 bytes, **a placa NAO reiniciou**, e a coleta
  largou o dia em vez de escrever por um descritor morto (`gravacao de leitura
  falhou; a largar o dia`). Ao repor o cartao, a geracao de montagem reabriu o
  servidor sozinha — que e exactamente o caso que, com o flag booleano da
  primeira versao, deixava o FTP a responder 550 ate ao reboot.

### Apanhado na revisao da T12 — o caminho de ESCRITA nao segue a regra nova (2026-07-31)

- [ ] **O `sd.h` passou a exigir uma disciplina que so o FTP cumpre.** Desde a
  T12.1 o header diz por escrito que `armazenamento_montado()` e uma
  **fotografia, nao uma reserva**: entre o teste e o `fopen` seguinte o cartao
  pode ter sido desmontado, e por isso cada dono de ficheiros tem de marcar-se
  "fechado para o negocio" no proprio gancho, sob trava propria, para que a
  ABERTURA seguinte falhe. O `ftpd.c` cumpre (guarda de geracao + trava). O
  caminho da prova **nao**: `arquivo.c:364` e `coleta.c:361` continuam a
  guardar-se so com `armazenamento_montado()`, e a coleta nao tem trava nenhuma
  a volta da abertura. A janela e real — abrir o ficheiro do dia entre o
  `largar_arquivos()` devolver e o `esp_vfs_fat_sdcard_unmount` acabar da um
  `FIL` libertado por baixo do descritor.
  **Nao e regressao da T12** (era assim antes, e antes havia um dono so); o que
  a T12 fez foi escrever a regra no header e cumpri-la de um lado. Fechar do
  outro e a mesma correccao que ja esta feita no `ftpd.c` — copiar-lhe a forma.

- [ ] **Um cartao tirado a meio de um `LIST` pode dar listagem truncada com
  `226 OK`.** O `readdir` a devolver NULL nao se distingue de fim de directorio,
  e o `montado` fica 1 ate a sonda seguinte (ate 5 s). O `RETR` nao tem o
  problema porque sabe o tamanho anunciado e uma leitura curta vira `426`.
  Uma listagem a menos e um dia de prova que o Hub nunca vai buscar.

- [ ] **A tabela de ganchos ficou CHEIA:** `MAX_GANCHOS 2`, ocupados pela coleta
  e pelo ftpd. Um terceiro dono de ficheiros leva `ESP_LOGE` no arranque e fica
  com descritores pendurados no desmontar. Subir o numero e trivial; sabe-lo
  antes de precisar e que interessa.

- [ ] **Corrida que nenhum contador fecha, e que nao tem arranjo em software:**
  cartao tirado e reposto mais depressa do que a sonda de 5 s nao gera gancho,
  nem desmontagem, nem viragem de geracao — e o modulo continua a servir um
  volume FatFs velho. A placa nao tem pino de deteccao de cartao
  (`docs/HARDWARE.md` §6). E observacao de bancada, nao correccao.

### Deixado em aberto pela ligacao coleta<->arquivo (2026-07-30)

Os nove riscos que a task recebeu por escrito estao todos fechados e
verificados, e a revisao fechou mais quatro por cima deles (ver "Feito"). O que
fica em aberto:

- [ ] **Um REINICIO a meio do dia solta o congelamento do instantaneo.** A
  variante SEM reinicio esta fechada — o congelamento passou a estar preso ao
  DIA (`s_cfg_dia`) e nao ao "ha ficheiro aberto", portanto uma falha de
  gravacao ou o cartao a sair ja nao abrem a porta a config nova. O que sobra e
  o reinicio: o `s_cfg_dia` vive em RAM, e depois de arrancar nao ha como saber
  com que config o `.parcial` que esta no cartao foi criado — o cabecalho nao
  regista a `config_version`. O arranque adopta a config corrente e retoma o
  mesmo ficheiro.
  **Observado na bancada:** v7 (16 canais) escreveu ate a linha 290, reiniciou-se,
  e a v8 (2 canais) continuou a partir da 291 no MESMO ficheiro. A cadeia esta
  intacta e o validador aceita — o cabecalho nao contem cadastro de canais — mas
  o dia fica com dois conjuntos de `sensor_id`, e o servidor ingere ids que o
  cabecalho assinado nunca declarou.
  **Caso pior:** se o `coletor_id` ou o `hub_id` mudarem, o NOME do ficheiro
  muda, o arranque cria um `.parcial` novo para o mesmo dia, e o antigo fica
  orfao com um nome que a varredura — que monta os nomes a partir dos ids
  CORRENTES — nunca mais consegue formar. Fica no cartao para sempre.
  Fechar isto exige comparar o cabecalho do `.parcial` existente com o
  instantaneo antes de retomar, ou varrer por padrao em vez de por nome.

- [ ] **Passar o `timezone_offset` da config ao `relogio.c`.** O risco imediato
  esta TAPADO pela porta da frente: o `config_parse` recusa agora qualquer
  `timezone_offset` que nao seja `-03:00`, com teste de host. A razao e que o
  campo entra no cabecalho ASSINADO mas nao chega ao relogio — o `relogio.c` tem
  o fuso fixo em `TZ_COLETOR "<-03>3"` e e de la que sai o offset de CADA LINHA.
  Um cadastro com `-05:00` produzia um ficheiro cujo cabecalho diz -05:00 e
  cujas linhas dizem todas -03:00, e como o validador do servidor e puramente
  criptografico esse ficheiro VALIDAVA. Uma hora errada que valida e a pior
  coisa que uma trilha de auditoria pode conter.
  **O que falta e o arranjo de verdade:** o `relogio_iniciar()` passar a receber
  o fuso da config (e a re-aplica-lo na viragem do dia, nunca a meio), e so
  entao levantar a recusa no `config_parse`. Ate la, um cliente fora de
  `-03:00` nao arranca — e isso e melhor do que arrancar a mentir.

- [x] ~~**A marca de agua da pilha nao foi RE-medida com o laco completo.**~~ —
  MEDIDA 2026-07-30, e agora e medida sozinha: o batimento loga
  `uxTaskGetStackHighWaterMark` de 30 em 30 s. Na bancada, mesma placa, mesma
  tarefa `coleta` de 8192 bytes:
  **4580 bytes livres sem arquivo aberto, 2724 com o arquivo a assinar** — ou
  seja ~5,5 kB de pico com a cadeia inteira (leitor -> detector -> formato ->
  assinador -> FatFs -> SPI) e a varredura de orfaos por baixo. Os 4096 antigos
  nao chegavam, e os 8192 tem 33% de folga. O numero antigo (2304 livres) era da
  `test_target_arquivo` e incluia o Unity e os buffers do teste; ja nao e ele que
  se cita.

- [ ] **As `linhas_descartadas` continuam so no log.** O DESIGN §"Regra de ouro"
  manda leva-las ao diagnostico E ao MQTT. A ligacao ja tem o cliente MQTT a
  mao; nao foi feito porque nao estava nos nove riscos e nao ha campo no
  payload de status para isso.

- [ ] **CROSS-REPO `odoo_sentinela`: as agregacoes contam as leituras offline.**
  Uma leitura `sensor_offline` leva `valor = 0.0`, e as continuous aggregates do
  hub nao filtram por estado — `timescale/init.sql:34-44` e `51-60` fazem
  `min/max/avg(valor)` agrupado so por sensor e bucket. As 318 linhas offline
  que esta bancada gravou hoje sao 318 zeros nos rollups horario e diario.
  **Precisa de `WHERE status_leitura = 'ok'` nas duas vistas ANTES de aparecer
  dado de transdutor a serio**, senao as primeiras leituras verdadeiras caem
  dentro de agregados ja poluidos. Nao e deste repositorio; e consequencia
  directa de gravarmos a linha offline, que o DESIGN §172 manda gravar.

- [ ] **`ARQUITETURA.md` §4 esta desactualizado por esta task** — descreve o
  `montar_canais()` com a tabela fixa, o batimento a contar ciclos, e diz que
  "gravação em arquivo assinado ainda não está integrada a este loop". As tres
  frases deixaram de ser verdade. §5 tambem ganha o `arquivo_selar_orfaos` e a
  regra do instantaneo. **Perguntar ao user antes de mexer** (CLAUDE.md do
  projecto).
  **Acrescentou-se mais, com as partes encadeadas do dia (Task 4, 2026-08-01):**
  um dia selado deixou de ser um beco — o `arquivo_abrir` abre a parte seguinte,
  o nome ganha `.pN` da parte 2 em diante, o cabecalho dessa parte sobe a
  `schema_version: 4` com `parte`/`seq_inicial`/`continua_de_hash`/`origem`, e a
  cadeia do DIA passa a atravessar varios arquivos (a parte N semeia no
  `hash_final` da N-1, nao no proprio cabecalho). O `total_linhas` do rodape
  passou a ser CUMULATIVO do dia, nao da parte. Sao mudancas de contrato de
  arquivo assinado, portanto §4/§5 e o que o doc diga sobre o nome do arquivo.

### Deixado em aberto pela T11 — agente de configuracao (2026-07-30)

- [x] ~~**A coleta ainda NAO le a config.**~~ — FEITO 2026-07-30. O
  `montar_canais()` e a tabela `PADRAO[]` foram apagados; canais, ids, fuso,
  `alarme_n` e `alarme_margem` vem de `config_copiar_vigente()`. Antigo: O `config_vigente()` ja devolve uma
  config validada (do NVS, do broker ou o fallback RDC 15) e o batimento de
  status ja publica a `config_version` verdadeira, mas o `montar_canais()` do
  `coleta.c` continua com a tabela fixa de dois canais e os limiares
  inventados. **Trocar a tabela por `config_vigente()->canais` e o
  `HISTERESE_N`/`MARGEM_SAIDA` pelos campos da config** e trabalho da task de
  ligacao, junto com o arquivo e o assinador — sao a mesma costura e partilham
  a decisao de "o que fazer quando a config muda a meio do dia" (canais novos,
  canais que desapareceram, um `sensor_id` diferente no meio de um ficheiro ja
  assinado). Fazer isto sozinho aqui trocaria dois canais que funcionam na
  bancada por quatro canais de fallback que ninguem mediu.

- [x] ~~**Decidir o que mostrar no vidro em fallback.**~~ — FEITO 2026-07-30:
  status `por_configurar` (o tile fica cinzento e o valor congela), sem alarme,
  sem publicacao e sem ficheiro. Antigo: **O fallback RDC 15 nao tem escala nem faixa, de proposito, e isso
  significa que os seus valores nao sao leituras.** Nao se sabe que transdutor
  esta ligado, portanto `tem_map = 0` e o valor que sai e o bruto do ADC
  comparado com 18-22 C. Ou seja: um coletor em fallback vai alarmar quase de
  certeza, e o alarme nao quer dizer nada. Isto cumpre o "nunca operar sem
  limiar" do DESIGN §5, mas quem ligar a coleta a config tem de decidir o que
  mostrar no vidro nesse estado — provavelmente "por configurar" e nao um
  numero. O `config_identidade_completa()` ja distingue o caso.

- [ ] **Tamanho do blob de config contra a particao `nvs` de 64 kB.** Teto
  aceite: `CONFIG_JSON_MAX` = 8 kB (medido: 16 canais com todos os campos no
  comprimento maximo dao ~7,2 kB; com ids curtos, 5,6 kB). Isso e 12,5% da
  particao, em paginas de 4 kB, **na mesma particao onde vive `ec_priv`**. Se o
  cadastro real se aproximar disto, mover a config para particao propria —
  decidir **antes** do enrolment, porque redimensionar particoes depois de haver
  chaves em campo perde-as. Nenhum caminho novo chama `nvs_flash_erase`.

- [ ] **~9,9 kB de BSS novos** (`xtensa-esp32s3-elf-nm src/rede/config_agente.c.o`:
  `s_vigente` 4 968 B + o `nova` estatico do `config_aplicar` 4 968 B). O
  estatico e deliberado — `config_aplicar` corre na tarefa do cliente MQTT e um
  `config_t` na pilha dela seriam 5 kB que nao controlamos. Se algum dia houver
  um segundo chamador noutra tarefa, esse `static` precisa de trava.

- [x] ~~**A metade NVS/MQTT do agente NUNCA CORREU**~~ — **corrida na bancada
  2026-07-30**, contra o Mosquitto do hub e do lado do broker, nao do coletor.
  Placa `COL-ESP32-02` (COM9, a que esta sem N4). Os quatro passos da receita
  passaram, e mais um que nao estava previsto:
  0. **Os 8 kB de heap do buffer de entrada sao alocados sem problema.** Era o
     risco novo que a subida de `buffer.size` trazia — se falhasse, o cliente
     MQTT nao arrancava. Nao falha: a placa liga e publica telemetria.
  1. **16 canais, 5655 bytes, seis fragmentos: `config_version_aplicada` foi de
     0 a 7.** E o caso que so a placa ve, e o que estava mudo antes da
     correccao. Log: `config v7 aplicada: HUB-0001A2F3/COL-ESP32-02, 16 canais`.
  2. **NVS confere:** `config v7 gravada (5655 bytes)`; depois **apagou-se o
     retido do broker** e reiniciou-se por `esptool --after hard-reset`. A placa
     voltou com `uptime_s: 106` e `config_version_aplicada: 7` sem ninguem lha
     dizer.
  3. **Versao 6 ignorada**, fica em 7, sem reinicio (uptime 317 -> 423 s).
  4. **A bomba de aninhamento nao faz nada:** 200 niveis publicados, uptime
     423 -> 528 s, versao intacta. Publicada NAO retida de proposito — se a
     guarda falhasse era um reinicio em vez de um ciclo permanente.
  Observado de passagem, e confirma o caminho percorrido: o status logo a
  seguir a aplicar leva `sd_livre_kb: 0`, porque o `ao_config` passa zero para
  nao ler o cartao na tarefa do MQTT; o batimento seguinte, vindo da coleta,
  traz o valor real.

  **Continua sem teste automatico.** O que ha e este registo. Uma regressao
  aqui volta a ser muda — se o `mqtt_cliente.c` ou o `config_agente.c` mexerem
  no buffer, na guarda de fragmentacao ou no NVS, repetir a receita.

- [ ] **A bancada tem DUAS placas, e o TODO falava de uma.** `COL-ESP32-01` em
  COM3 (com o N4AIB16 ligado) e `COL-ESP32-02` em COM9 (sem N4). O N4 tem de
  sair para gravar — partilha o GPIO43/44 com a UART0 do bootloader da ROM —
  portanto grava-se na COM9 e le-se barramento real na COM3. Distinguem-se pelo
  `sd_livre_kb` do status retido, que difere entre os dois cartoes.
  **Abrir a porta serie reinicia a placa** mesmo com DTR/RTS desligados no
  .NET (armadilha 13): para reiniciar de proposito usar
  `esptool --chip esp32s3 --port COM9 --after hard-reset chip-id`; para NAO
  reiniciar, olhar pelo broker.

- [ ] **A tela de configuracao continua sem broker/porta/`coletor_id`/FTP.**
  Fora do escopo da T11, que trata da config que desce do Odoo; o que o painel
  grava sao os campos de bootstrap (o `mqtt_cliente` le `mqtt_host`,
  `mqtt_porta`, `coletor_id` e `hub_id` do NVS).

- [x] ~~**OS DOIS `coletor_id`.**~~ — FEITO 2026-07-30: o `config_aplicar` leva o
  id do topico (`mqtt_coletor_id()`) e devolve `CONFIG_ERRO_OUTRO_COLETOR` se
  nao bater; o `config_carregar_nvs` faz a mesma comparacao ao arrancar. Tres
  testes de host e confirmado na bancada. Antigo: O
  `s_coletor` do `mqtt_cliente.c` (NVS, com `"COL-TEST-01"` por omissao) decide
  TODOS os topicos; o `coletor_id` da config decide o nome do ficheiro e o
  cabecalho assinado. Nada os compara, e uma discordancia nao tem sintoma
  nenhum ate um auditor por o ficheiro ao lado do broker.
  **Recomendacao da revisao, que subscrevo: o `config_aplicar` deve RECUSAR uma
  config cujo `coletor_id` nao seja o do topico subscrito** — uma config
  destinada a outro coletor a chegar ao nosso topico e erro de cadastro, nao um
  pedido de mudanca de nome. E uma comparacao. Nao esta feito porque o
  `config_aplicar` e a metade pura (nao conhece o topico) e a decisao de onde
  passar o id de referencia pertence a task de ligacao, que ja vai mexer nesta
  fronteira.

- [x] ~~**Config a mudar a meio do dia com um `.parcial` aberto.**~~ — FEITO
  2026-07-30 pela forma preferida (instantaneo congelado ate a viragem). Nao
  cobre o caso do REINICIO — ver a seccao nova acima. Antigo: O cabecalho
  canonico e hasheado UMA VEZ na criacao: mudar um id ou o `timezone_offset` a
  meio deixa o resto do dia debaixo de um cabecalho que ja nao o descreve, e
  mudar um `sensor_id` emite linhas para um sensor que o cadastro do cabecalho
  nao contem. **Forma preferida:** aplicar mudancas de identidade e de fuso so
  na viragem do dia, mantendo o instantaneo tirado quando o ficheiro abriu. Isto
  ja tem o apoio no sitio — o `config_copiar_vigente()` existe precisamente para
  o arquivo guardar uma COPIA em vez de aliasar a vigente, que e tambem o que
  fecha a corrida da troca de config a meio de um ciclo.

- [x] ~~**O batimento de 30 ciclos.**~~ — FEITO 2026-07-30: conta microssegundos
  (`esp_timer_get_time`), como o `SD_VERIFICA_US`. Medido no broker: 31 s entre
  publicacoes, contra os ~3 min que dava antes. Antigo:
  ciclos passa a ser um periodo de relogio que varia com o cadastro.** Ja esta
  registado abaixo que ele conta ciclos e nao tempo; com a config a mandar no
  ritmo do ciclo, o erro deixa de ser constante e passa a depender do cliente.

### Apanhado na revisao da T8 — arquivo diario (2026-07-30)

Os tres defeitos criticos que a revisao encontrou estao **corrigidos**, com
teste de host vermelho-antes-de-verde para cada um (`test/test_arquivo_cauda`).
A causa era uma so: o `arquivo_reparar_cauda` tratava qualquer linha `#` como
cabecalho ate aparecer corpo. O `# hdr_sig:` passou a ser o terminador do
cabecalho, que e o que ele sempre foi na pratica. O que fica em aberto e o que
so a task de ligacao a coleta pode fechar:

- [x] ~~**A viragem do dia tem de SELAR antes de abrir o dia seguinte.**~~ —
  FEITO 2026-07-30 (`selar_dia()` antes de `abrir_dia()`). Antigo: O
  `arquivo_abrir` fecha o descritor anterior sem selar, portanto um
  `abrir(dia_novo)` a meia-noite abandona o `.parcial` de ontem. Selar
  explicitamente primeiro, e so depois abrir.

- [x] ~~**Ninguem varre `.parcial` orfaos no arranque.**~~ — FEITO 2026-07-30:
  `arquivo_selar_orfaos()`, com teste de host que prova que sela ontem, poupa
  hoje e nao toca no ficheiro de outro coletor. Antigo: O equivalente do
  `recuperar_pendentes` do `hub/arquivo_diario.py`. Sem isso um dia que ficou
  por selar (queda de energia) nunca chega ao servidor — fica `incompleto` para
  sempre, se e que chega.

- [ ] **O `arquivo_selar` sobrescreve `a->hash`/`a->seq` a partir do ficheiro.**
  E correcto de propósito (a reparacao e a verdade, nao a memoria), mas
  significa que uma reparacao que corte de mais substitui em silencio um estado
  em memoria que estava bom. Quem chamar tem de saber disso.

- [ ] **As `linhas_descartadas` so vao para o log.** O DESIGN §"Regra de ouro"
  manda registar o descarte no diagnostico E por MQTT — um coletor que deitou
  fora cauda tem de o dizer, senao o dado desaparece sem rasto visivel de fora.
  Fica para a task de ligacao, que e quem tem o cliente MQTT a mao.

- [ ] **A nota de serializacao em `arquivo.h` e carga util, nao decoracao.**
  Escrever de outra tarefa que nao a que chama `armazenamento_reavaliar()` exige
  uma trava a volta das duas coisas: partilham o SPI e o expansor I2C do CS.
  Hoje sao a mesma tarefa e por isso nao ha trava nenhuma.

- [x] **A config que vem do Odoo tem de ser limpa de `\r` (e de `\n`) na T11.**
  Feito em 2026-07-30 (`config_agente.c`): **todos** os campos de texto que
  vem da config passam pelo `formato_identificador_valido` (recusa `|`, `\n`,
  `\r`), e os QUATRO ids que formam caminho recusam ainda vazio, `.`, `..`,
  `/` e `\` — as regras do `validar_segmento_path`. A recusa e da config
  inteira e **nao substitui a vigente**, que era a outra metade da regra.
  Continua por alargar o `contrato/formato.py` do lado do servidor, senao os
  dois lados divergem. O texto original fica abaixo por causa da analise.
  O `formato_montar_cabecalho` valida so os QUATRO ids; `firmware_version`,
  `timezone_offset`, `data_referencia` e o fingerprint entram sem verificacao
  nenhuma, e vao passar a vir do cadastro. Um `\r` num deles nao parte a cadeia
  (fica dentro da regiao hasheada dos dois lados) mas suja o cabecalho que o
  servidor le, e um `\n` **forja uma linha de cabecalho inteira** — e a
  assimetria que o `formato.c` documenta e que existe tambem no
  `contrato/formato.py`. A limpeza pertence a validacao de config, na entrada:
  recusar no `arquivo.c` transformava um erro de digitacao numa falha de
  gravacao, que e pior. Alargar a validacao dos dois lados ao mesmo tempo, ou
  eles divergem byte a byte.

- [ ] **Chamar `arquivo_fechar()` quando o cartao sair.** Ja existe e e o que
  evita escrever por um `FILE*` cujo `FIL` o `esp_vfs_fat_sdcard_unmount` ja
  libertou. O `arquivo_registrar_linha` ja se protege com
  `armazenamento_montado()`, mas fechar e o que liberta o descritor.


### Apanhado na revisao da T7 — assinador (2026-07-29)

- [ ] **Ninguem chama `assinador_iniciar()` nem `arquivo_abrir()` no firmware
  de PRODUCAO — e agora e a coleta que tem de chamar.** A T8 fez o modulo
  (`src/armazenamento/arquivo.{c,h}`), provou-o no alvo e validou um `.txt`
  selado contra o `ingestao/validador.py` real, mas **nao ligou a coleta a
  ele**: isso exige `coletor_id`/`hub_id`/`cliente_id`/`site_id` vindos da
  config (T11), viragem de dia pelo relogio, e selagem no arranque dos dias que
  ficaram por selar. Conferido com `xtensa-esp32s3-elf-nm firmware.elf`:
  `arquivo_*`, `assinador_*` e `formato_encadear` **nao aparecem** no ELF de
  producao — o `--gc-sections` continua a deita-los fora. Ou seja: o coletor
  ainda produz telemetria, nao prova. Dizer isto por extenso porque um
  `pio run` com SUCCESS nao prova nada sobre codigo que nao esta la.
  Enquanto isso nao acontecer, os 4 kB extra da pilha da coleta sao heap
  gasto sem uso.

- [x] **Pilha da tarefa de coleta subida para 8192 na T8 — e MEDIDA.**
  `test_target_arquivo` corre numa tarefa `"coleta"` de 8192 e imprime a marca
  de agua: **2304 bytes livres de 8192** depois de percorrer
  `formato_linha_leitura` -> `assinador_assinar_hash` -> FatFs -> SPI. Cerca de
  1,1 kB desse pico sao buffers do proprio teste; mesmo descontando-os sobram
  ~4,8 kB, ou seja **nao cabia nos 4096 antigos**. O piso estatico que estava
  aqui (~2 336 + ~2 000 B por soma de `entry a1,N`) subestimava, como se
  esperava. E um **limite superior** da folga em producao, nao o numero final:
  a medicao correu numa tarefa sem os frames do Modbus/leitor por baixo. Baixar
  de 8192 exige repetir a medicao.

- [ ] **O fingerprint real transborda a tela da chave publica.**
  `assinador_fingerprint` produz 95 caracteres (`AA:BB:…`); o
  `FINGERPRINT_EXEMPLO` em `src/ui/ui_config.c:73` tem 19, e o rotulo em
  `ui_config.c:644` e `lv_font_montserrat_28` em x=340, sem largura e sem
  quebra, num painel de 800 px — o valor verdadeiro sai pela direita. Ou mostrar
  forma curta (os primeiros 8 octetos), ou por largura + `LV_LABEL_LONG_WRAP`.
  Faz parte do item "trocar o PEM/fingerprint de exemplo", agora com medida.

### Apanhado na revisao final do lote T1-T3 (2026-07-29)
- [ ] **`pio run -e coletor` tem de ser gate de merge para qualquer lote que
  acrescente um subdiretorio de topo em `src/`.** Tres rondas de revisao por
  task passaram com o build do alvo PARTIDO, porque nenhuma delas alguma vez
  construiu o alvo — so `pio test -e native`, que nao pode ver uma colisao
  que so existe no include path do ESP-IDF. Falha concreta encontrada: o
  `-Isrc` vivia em `[env]`, portanto ia para a linha de comando de TODAS as
  unidades de compilacao do ESP-IDF, e `src/crypto/sha256.h` (novo na T1)
  tapava o `crypto/sha256.h` do `wpa_supplicant`, que 23 ficheiros incluem
  por esse caminho exacto — `sae.c` falhava com `did you mean 'sha256_hex'`
  em vez de encontrar a funcao do `wpa_supplicant`. Corrigido movendo
  `-Isrc` para `[env:native]` (comentario em `platformio.ini` explica
  porque). **Daqui para a frente:** qualquer PR/lote que crie um
  subdiretorio novo em `src/` corre `pio run -e coletor` antes de fechar,
  nao so o `pio test -e native` — o host suite mede o contrato, nao o
  build do firmware real. Detalhe completo em
  [docs/ARMADILHAS-ESP32-LVGL.md#15](docs/ARMADILHAS-ESP32-LVGL.md#15-novo-src-de-topo-tapa-um-header-do-esp-idf-e-só-o-alvo-vê).

### Apanhado na revisao de qualidade da T2 (2026-07-29)
- [ ] **`pio test -e native -f test_formato` ja nao seleciona os testes da T2.**
  O `-f` do plano usa fnmatch e `test_formato` nao casa com `test_formato_linha`
  — esse comando corre so os 13 casos de `test_formato`, nao os 24+ que existem
  hoje. Usar `-f "test_formato*"` (com aspas, senao o shell expande) ou
  `pio test -e native` sem filtro nenhum. As contagens de testes no texto do
  plano ja estao desatualizadas por este motivo — nao confiar nelas, correr e
  contar.
- [ ] **`fmt_valor`/`fmt_coef` devolvem `void` e truncam em silencio**, o que
  contradiz a regra que `src/rede/mqtt_payload.h:16-18` ja diz por escrito
  ("Nunca truncam: meio JSON e pior do que nenhum") — aqui e meia linha de um
  registo assinado e encadeado por hash. Exposicao hoje e pequena: `escala.c`
  limita a leitura de 4-20 mA e so haveria risco com `|v| >= 1e30`. Mas a T3
  traz `limite_min_vigente`/`limite_max_vigente` vindos de config do Odoo, bem
  menos limitados. Devolver `int` de `fmt_valor`/`fmt_coef` e a forma certa,
  mas muda uma assinatura dada pelo plano — decisao de escopo da T3, nao desta.
- [ ] **Confirmar `CONFIG_NEWLIB_NANO_FORMAT=n` no `sdkconfig.coletor` GERADO,
  no proximo acesso ao hardware.** A linha foi adicionada ao
  `sdkconfig.defaults`, mas essa maquina ja tinha um `sdkconfig.coletor`
  (gitignored, persiste — armadilha 4) que por acaso ja concordava. Isso prova
  o estado actual, nao que a linha nova "pega" nalguma maquina futura. Prova
  real: `rm sdkconfig.coletor && pio run -e coletor` e grep no
  `.pio/build/coletor/config/sdkconfig.h` regenerado.
- [ ] **`fmt_valor`/`fmt_coef` com `max == 0`: guarda so verificada por ASan,
  nao pelos testes de host.** Sem o `if (max == 0) return;`, o defeito e uma
  LEITURA fora dos limites dentro do `strchr` — nao produz um valor errado
  para comparar, so um comportamento indefinido que o Unity nao apanha
  (confirmado: apagar a guarda deixa a suite toda verde, 13/13). Nao
  acrescentar um teste de fachada aqui — a prova que existe e o ASan
  (`gcc -fsanitize=address`), relatada na revisao da T2. Nao apagar a guarda
  achando que "nada a testa".

### Apanhado ao medir o buzzer (2026-07-29)
- [ ] **O batimento de status MQTT conta ciclos, nao tempo.** `coleta.c` publica
  o status retido em `ciclos % 30`, documentado como "de 30 em 30 s". Medido na
  bancada: **o ciclo de coleta nao corre a 1 Hz** — com o RS-485 sem dispositivo
  cada leitura espera o timeout e uma volta leva varios segundos, portanto o
  batimento sai a cada ~3 minutos. A sonda do cartao tinha o mesmo defeito e ja
  passou a contar microssegundos (`SD_VERIFICA_US`); esta ficou por corrigir
  porque nao e deste ramo. **Importa:** o design usa este batimento como prova de
  vida do coletor para a SPA, e um sinal de vida tres minutos atrasado e um sinal
  de vida que mente.
- [ ] **A coluna de alarmes reconstroi todos os cartoes LVGL a cada segundo**
  enquanto houver algum alarme activo. O `ui_alarme_mostrar` marca `fita_suja` em
  TODAS as chamadas e nao so na borda, e o `coleta.c` re-reporta cada alarme
  activo por ciclo. Predatava este trabalho e nada foi mudado; fica registado
  porque e o tipo de rotatividade de objectos por segundo de que a armadilha 11
  fala.

### Divida conhecida da UI
- [ ] **Flush nao espera pelo VSYNC antes do `lv_display_flush_ready`.**
  `descarregar()` em `ui.c` chama `esp_lcd_panel_draw_bitmap` e logo a seguir
  `lv_display_flush_ready`. Com `num_fbs = 2`, `rgb_panel_draw_bitmap` **nao
  bloqueia** — limita-se a mover o ponteiro do DMA para o outro framebuffer, sem
  esperar pelo VSYNC ([lvgl#6545](https://github.com/lvgl/lvgl/issues/6545), com
  o maintainer do LVGL a confirmar que e preciso esperar). O LVGL pode portanto
  comecar a desenhar num buffer que o painel ainda esta a ler ate ao fim do
  quadro corrente. E uma corrida real, independente da largura de banda — nao da
  drift, da tearing/artefactos pontuais. O remedio e o padrao do projecto irmao
  FITADIGITAL: `xTaskNotifyFromISR` no callback de VSYNC e `ulTaskNotifyTake`
  no flush antes do `flush_ready` (~8 linhas).
  **Nao se manifesta hoje** — o Afonso inspeccionou o painel depois do fix da
  linha de cache e nao ha artefactos nenhuns. Fica registado porque a corrida
  existe no codigo e a janela para ela abrir cresce com a carga: e sob
  MQTT+RS485+SD que o FITADIGITAL a apanhou. Reavaliar quando a T10 entrar, nao
  antes — sem sintoma nao ha como saber se o patch serviu de alguma coisa.
- [ ] **`CONFIG_SPIRAM_XIP_FROM_PSRAM` por ligar, quando houver MQTT/SD.**
  Recomendacao explicita da doc do `esp_lcd` para o modo bounce buffer, e imuniza
  contra o segundo modo de falha da FAQ: a PSRAM fica indisponivel durante
  escritas a flash (NVS, Wi-Fi, OTA), e ai o painel escorrega mesmo com banda de
  sobra. **Nao ligar agora**: o drift esta a 0 e nao ha carga de rede nenhuma no
  firmware, portanto ligar isto hoje e mexer numa variavel que nao se consegue
  medir. Fica para quando a T10 (MQTT) e a T8 (SD) entrarem — que e exactamente
  quando o FITADIGITAL viu o tearing aparecer. Nessa altura, tambem
  `COMPILER_OPTIMIZATION_PERF` (estamos em `_DEBUG`, ou seja `-Og`) e o bounce
  buffer de `LARGURA * 10` para `* 20`, mas **nunca `* 40`** — o FITADIGITAL
  tentou e esfomeou a heap interna (`xTaskCreate` a devolver `pdFAIL` no
  MQTT/AsyncTCP, Wi-Fi em loop de `AUTH_EXPIRE`).
- [ ] **O detalhe nao sabe o endereco Modbus do canal.** `ui_detalhe.c` mostra
  "Dispositivo: responde / <status>" a partir do `status_leitura`, que e o unico
  estado por canal que existe hoje. O design §6 pede "estado do dispositivo Modbus
  que serve o canal"; o endereco so entra no `ui_sensor_t` com a T9 (leitura real do
  RS-485). Ligar entao, e ai a linha passa a poder dizer o endereco e a latencia.
- [ ] **Tela de configuracao aplica WiFi e PIN, o resto ainda nao.** Desde
  2026-07-28 o SSID e a senha persistem em NVS (`wifi_ssid` / `wifi_senha`) e o
  botao "Gravar WiFi" grava-os; o WiFi furou a fila da T11 porque sem rede nao ha
  broker nem hora por NTP. Falta ligar host/porta do broker, `coletor_id` e
  credencial FTP ao agente de configuracao (T11). O aviso no ecra diz quais
  gravam e quais nao.
- [ ] **O WiFi so liga no reinicio seguinte a gravacao.** `wifi_iniciar()` corre
  uma vez no arranque e le o NVS ai. Gravar credenciais novas com o aparelho a
  correr nao reconecta — o ecra diz isso por escrito, mas em campo obriga a um
  reinicio que o tecnico pode nao esperar. Reconectar sem reiniciar quando a T11
  existir, que e quem vai receber config em runtime de qualquer maneira.
- [ ] **QR e fingerprint da chave publica sao de exemplo.** `PEM_EXEMPLO` /
  `FINGERPRINT_EXEMPLO` em `ui_config.c`, marcados como exemplo no ecra e no codigo.
  Trocar pela pubkey real quando o assinador (T7) existir.
- [x] ~~**Direccao da violacao tem duas fontes.**~~ Fechada pela T9/T4: o
  `coleta.c` passa `s_estado[i].tipo_evento` do detector ao `ui_alarme_mostrar`,
  com o comentario a dizer porque — "a direccao vem do detector, nunca dos
  limites: e ele que viu a sequencia".
- [ ] **`ui_mock.c` deixou de ser chamado, mas continua a compilar.** O
  `main.c` chama `coleta_iniciar()` e ja nao `ui_mock_iniciar()`, portanto o
  gerador falso — incluindo o `semear_historico()` dos 60 episodios — e codigo
  orfao. **Nao apagar**: e o unico caminho para exercitar as telas sem barramento
  nem cartao, e foi assim que os quatro estados do historico foram verificados.
  Continua a ser compilado, portanto uma mudanca de assinatura parte o build em
  vez de apodrecer em silencio — que e a parte que importa. Decidir se fica atras
  de um flag de build ou se se assume como ferramenta de bancada.
- [ ] **`ui_historico_reconhecer` nao tem chamador nenhum.** E o unico ponto de
  entrada que pega a trava por quem chama; o caminho travado nunca correu. Fica
  assim ate haver quem reconheca — o que arrasta a questao de quem assina, que o
  design poe no tier regulado.

### Host / native (sem hardware)
- [x] T1 — SHA-256, base64, cabeçalho canônico + seed da cadeia — 2026-07-29, `a24645a`
- [x] T2 — `fmt_num` + linha de leitura — 2026-07-29, `9d99b71`
- [x] T3 — Linha de alarme + rodapé — 2026-07-29, `90ebb3f`
- [x] T4 — Detector de alarme (histerese N=3) — 2026-07-28, `858dea5`
- [x] T5 — Escala, calibração, filtro EWMA — 2026-07-28, `39da0e7`
- [x] T6 — Modbus RTU (CRC16, frames) + decode N4AIB16 — 2026-07-28, `1f47b3c`

### Alvo (ESP32)
- [x] T7 — Assinador ECDSA P-256, chave em NVS — feito, fundido em `1ae59ff`
- [x] T8 — Arquivo diário no SD (FatFS, `.parcial`, reparo de cauda, selagem) — feito e
  validado contra o `ingestao/validador.py` real. O texto abaixo é histórico.
  **Tres coisas que quem escrever a T8 vai tropecar, apanhadas na revisao da T3
  e deliberadamente NAO resolvidas ja (sem chamador ainda, resolver com o
  primeiro):**
  - `encadear` (o SHA-256 do hash anterior + linha, que e a regra de
    encadeamento congelada) e `static` em `formato.c`. O reparo de cauda le
    uma linha de TEXTO do cartao, nao 15 campos tipados, portanto nao pode
    passar por `formato_linha_*`. Sem exportar como `formato_encadear`, a T8
    ou reimplementa a regra de encadeamento em `src/armazenamento/arquivo.c`
    — o contrato duplicado num segundo ficheiro — ou copia as seis linhas.
    Exportar quando o primeiro chamador da T8 existir, nao antes.
  - Nao ha constantes de tamanho, e **o proprio excerto de T8 do plano esta
    errado por causa disso**: usa `char linha[512]`, menor que o maximo que
    uma chamada bem sucedida pode produzir (`sem_hash` 511 + `|` + 64 hex +
    NUL = 577). Um chamador dimensionado para 512 recebe `-1` silencioso
    numa entrada longa mas legitima. `FORMATO_LINHA_MAX 577`,
    `FORMATO_RODAPE_MAX 256`, `FORMATO_HASH_HEX 65` entram com esse primeiro
    chamador.
  - Nada no lote actual (T1–T3) exercita um ficheiro inteiro de ponta a
    ponta — cabecalho -> seed -> linhas encadeadas -> rodape onde
    `hash_final` E o hash da ultima linha. Essa ligacao hoje so existe como
    coincidencia de literais entre dois binarios de teste separados. E
    trabalho da T8, e e exactamente onde uma quebra silenciosa da cadeia se
    esconderia.
  **Pilha medida (revisao da T3):** `formato_linha_alarme` fica em ~1,9 kB no
  pior caso a `-Os` em xtensa, dominado pelo caminho `%f` da newlib
  (`_svfprintf_r` sozinha sao 800 bytes, e `CONFIG_NEWLIB_NANO_FORMAT` esta
  por ligar, portanto e essa a rotina que corre). Contra
  `xTaskCreate(tarefa_coleta, "coleta", 4096, …)` isso e ~46% da pilha da
  tarefa, com o FatFS ainda por entrar na mesma cadeia de chamadas. A T3 nao
  piorou isto — a linha de alarme e 32 bytes mais rasa que a de leitura — mas
  precisa de uma verificacao de watermark antes de a T8 aterrar.
- [ ] **Qual das quatro correcções destravou o RS-485, por apurar.** A gravação que
  passou a ler levava tudo junto: `gpio_reset_pin` nos 43/44, re-sincronização no
  parser, `uart_wait_tx_done`, e 300 ms entre transacções. O frame chega limpo
  (`01 04 20 …`, sem lixo à frente), o que sugere que **não** foi a
  re-sincronização; os suspeitos são o `gpio_reset_pin` e o intervalo de 300 ms.
  Não bloqueia nada — o sistema funciona — mas saber qual era evitaria carregar
  três correcções desnecessárias para sempre. Apura-se removendo uma de cada vez.
- [x] T9 — Leitura real do barramento RS-485 — 2026-07-28. N4AIB16 no endereço 1
  lido na bancada: CH1 74,2 °C e CH2 5,1 Pa no vidro, cadeia conferida à mão do hex
  cru ao pixel (`0x05CB` = 1483 → 14,83 mA → 74,15 °C). O detector de alarme disparou
  sozinho no CH1 (`ACIMA`, com tempo decorrido na coluna), o que fecha também a
  dívida da "direcção da violação com duas fontes".
  Captura: `docs/capturas/t9-leitura-real-n4aib16.png`.
- [x] T10 — Cliente MQTT (telemetria, alarme, status retido + LWT) — 2026-07-28.
  Verificado contra o Mosquitto do hub (`192.168.0.211:1883`), do lado do broker e
  nao do coletor: telemetria em
  `sentinela/telemetria/HUB-0001A2F3/COL-ESP32-01/SNR-ESP32-0{1,2}`; alarme com as
  **duas bordas** (`entrada_alarme` a 21,59 °C e `saida_alarme` a 19,65 °C, com o
  limite temporariamente a 20 °C); status retido com batimento de 30 s; e LWT
  `{"estado":"offline"}` a substituir o retido com a placa presa no bootloader.
  Espia em `tools/mqtt_espia.py`.
  **Por ligar:** `mqtt_registrar_callback_config` existe e o cliente ja assina
  `sentinela/config/coletor/{coletor_id}`, mas ninguem regista callback — e a T11.
- [ ] **"Zerar CRC" pode deixar de ser uma linha de base na UI.** Decisao do
  Afonso (2026-07-28): os contadores de erros de CRC vivem **so em RAM** —
  reiniciar a placa zera-os, e nao vao para NVS nem para o arquivo. Confere com o
  resto: o CRC nao esta em nenhuma coluna do arquivo, nem de leituras nem de
  alarmes. E uma grandeza de sessao, para diagnosticar ali e naquele momento.
  O botao e hoje uma linha de base na UI (`base_crc` por linha em `ui_diag.c`)
  porque quando foi escrito nao havia contador nenhum para reiniciar. **Agora ha**:
  o `s_estat[].erros` do `leitor.c`. O caminho mais simples passa a ser o leitor
  expor um `leitor_zerar_erros()` e a UI deixar cair a base — menos estado em dois
  sitios, e sem o risco de a base e o contador discordarem.
- [x] T11 — Agente de configuração (config retida → NVS) — 2026-07-30
- [x] T12 — Servidor FTP read-only — 2026-07-31, fundido em `410d836`. Bancada:
  `tools/ftp_prova.py` com `== tudo passou ==`, ficheiro de 1,6 MB transferido, e o
  cartão retirado a meio de um RETR sem a placa reiniciar.
- [x] T13 — UI: dashboard de tiles — feito; as telas rodam com dados reais do N4AIB16.
  Dívida conhecida na seção "Dívida conhecida da UI".
- [x] T14 — UI: detalhe, diagnóstico, alarme, provisionamento — as quatro telas existem
  (`ui_detalhe.c`, `ui_diag.c`, `ui_alarmes.c`, `ui_config.c`) e foram usadas em bancada.
- [ ] T15 — Loop principal, rollover, watchdog
  — **o rollover esta PROVADO em 2026-08-02, num arranque so.** A `COL-ESP32-01`
  passou 20 h 40 min de soak sem um unico reinicio (uptime 73 546 s medido pelo
  status retido do MQTT) e virou a meia-noite sozinha:
  ```
  2026-08-02_HUB-0001A2F3-COL-ESP32-01_leituras.parcial   nascido 00:00
  2|2026-08-02T00:00:05-03:00|SNR-ESP32-02|...|5.021|Pa|modbus_rtu|ok
  174|2026-08-02T00:07:55-03:00|SNR-ESP32-02|...|5.084|Pa|modbus_rtu|ok
  corpo: 174 linhas   ok: 174   sensor_offline: 0
  ```
  Diferente da virada do dia 31, que aconteceu num dia com reinicios no meio,
  esta foi **limpa**: a mesma instancia do laco que arrancou as 03:28:57 do dia
  1 fechou o dia e abriu o seguinte. Baixado por FTP no minuto seguinte, nao no
  dia seguinte — ver [[baixar-a-prova-assim-que-sela]].

  **O que esta virada NAO prova, e vale dizer:** ela abriu um dia novo depois de
  20 h em que a placa nao gravou NADA, porque o `2026-08-01` estava selado desde
  as 03:28 e o `s_dia_recusado` a fez parar de olhar para o cartao. A virada
  funcionou; o dia inteiro antes dela e o defeito que o plano das partes
  encadeadas esta a consertar.

  Falta da T15: o watchdog, e exercitar a virada de proposito em vez de esperar
  por ela.
- [ ] T16 — Flash encryption + secure boot v2
- [x] T17 — Validação E2E contra `ingestao/validador.py` (**critério de aceitação**)
  — **CUMPRIDO em 2026-08-01**, placa `COL-ESP32-01` com o N4AIB16 no barramento:
  ```
  --- leituras ---  status: valido  motivo: None  linhas: 122
  --- alarmes  ---  status: valido  motivo: None  linhas: 0
  ```
  As 122 linhas sao **leituras REAIS**, todas com estado `ok` — nenhuma
  `sensor_offline`:
  ```
  1|2026-08-01T03:11:50-03:00|SNR-ESP32-01|temperatura|73.095|C|modbus_rtu|ok
  2|2026-08-01T03:11:50-03:00|SNR-ESP32-02|pressao_diferencial|5.505|Pa|modbus_rtu|ok
  ```
  A cadeia inteira, ponta a ponta, sem atalho em lugar nenhum:
  **RS-485 real -> escala -> detector -> linha assinada -> dia selado pelo laco
  -> baixado por FTP -> validado no hub com a chave publica desta placa.**
  A chave esta registrada nos dois lados: no `registro.json` do hub e no Odoo
  (`sensor_monitor.coletor` id 884, base `sentinela`), fingerprint
  `C0:6C:D0:85:...`, com o PEM conferido byte a byte contra o cabecalho.
  O arquivo de alarmes com ZERO linhas tambem valida — e a prova positiva de
  monitorizacao que o contrato exige todos os dias.

  **De passagem, e sem andaime nenhum: a virada da meia-noite selou o dia 31
  sozinha** (`2026-07-31_..._leituras.txt`, 1,5 MB, no cartao). E comportamento
  da T15 a funcionar antes de a T15 comecar.

- [ ] T18 — Rotação do SD + confirmação de download (`sentinela/coletado/...`)

### Infra (apanhado na UI Task 3)
- [x] ~~**PSRAM a 40 MHz não tem folga para o painel RGB.**~~ Feito:
  `CONFIG_SPIRAM_SPEED_80M=y` em `sdkconfig.defaults`. 36–37 Hz → 39,0 Hz estável.
- [ ] **`scripts/corrige_flag_map.py` não pega.** Com `framework = espidf` a flag
  `-Wl,-Map` não vem dos `LINKFLAGS` do SCons: é injectada por
  `espidf.py:1856` em `-DCMAKE_EXE_LINKER_FLAGS` e fica gravada no
  `CMakeCache.txt`/`build.ninja`. Um `extra_scripts` de SCons não lhe toca.

### Fora deste plano
- [ ] Lado Python (repo `odoo_sentinela`): `hub/coletores_externos.py`, `enviador_sftp` por coletor, `api/config_publisher.py` por coletor, campos FTP em `sensor_monitor.coletor`
- [ ] **O publicador por coletor tem de fazer o JOIN com `alarm_threshold`.**
  O serializador de canais do Odoo **não emite** `limite_min`/`limite_max` — os
  limiares vivem noutro modelo. O firmware (T11) já os parseia como chaves
  opcionais de topo do canal (`"limite_min": 18.0, "limite_max": 22.0`), e o
  esquema completo que o `api/config_publisher.py` tem de produzir está escrito
  em `src/rede/config_agente.h` e em [docs/ARQUITETURA.md §5.1](docs/ARQUITETURA.md).
  **Enquanto o join não existir, uma config vinda do Odoo chega sem limiar
  nenhum** — o coletor mede e grava, mas não alarma. É o mesmo buraco que os
  valores inventados do `coleta.c` tinham, mudado de sítio: deixa de ser um
  número errado no firmware e passa a ser um campo em falta no cadastro, que
  pelo menos se vê.
- [ ] Decidir tratamento do "parcial órfão" (design §10) — não bloqueia firmware

## Feito

- 2026-08-02 — **A heap deixou de viver so no serial** (duas saidas, no
  `master`).

  O travamento de ~38 h de uptime ficou sem diagnostico porque a unica medida
  de heap era um `ESP_LOGI` no batimento, e o USB Serial/JTAG desta placa
  emudece na segunda abertura da porta: observar a degradacao exigia um cabo
  ligado e uma sessao de terminal viva o dia e meio inteiro.

  Agora sao duas saidas, porque falham em situacoes diferentes: `heap_int_min_b`
  e `heap_dma_min_b` no status **retido** do MQTT (so os minimos — cada chave e
  contrato com o Hub, e o minimo e monotono, ja carrega a pior hora vivida), e
  uma linha de 5 em 5 minutos no `eventos.log` com os **quatro** numeros, que e
  a que sobrevive quando a rede morre primeiro. No incidente o MQTT calou-se as
  17:04 e o cartao continuou a aceitar linhas ate as 18:45.

  Os 5 minutos sao a conta escrita no `coleta.c`: 288 linhas/dia, ~21-23 KB/dia,
  o teto de 256 KB rodado em 11-12 dias. A cada batimento seria o teto rodado em
  pouco mais de um dia — um ensaio de 38 h perdia o proprio comeco.

- 2026-08-02 — **Partes encadeadas do dia: o coletor deixou de desistir**
  (ramo `feat/partes-encadeadas-do-dia`, fundido em `f27ff2a`).

  O defeito custou **~15 000 leituras** em 2026-08-01: dia selado as 03:28,
  reinicio 34 s depois, `s_dia_recusado` carimbado, e a placa parou de olhar
  para o cartao ate a meia-noite. Media, mostrava na tela e publicava no MQTT.
  Guardava nada. **A recusa em reabrir um dia selado esta certa** — o defeito
  era "nao tenho onde gravar" ser uma conclusao aceitavel para o codigo.

  O que passou a existir: um dia selado ou largado por falha de gravacao abre
  uma **parte nova encadeada** do mesmo dia. O dia comum continua a produzir o
  arquivo `schema_version: 3` identico ao de sempre, byte a byte; so uma parte
  nascida de anomalia sobe para o 4 e **declara no cabecalho assinado por que
  existe**. A `seq` corre continua pelo dia e a cadeia semeia no `hash_final` da
  parte anterior, portanto uma parte que suma passa a ser detectavel.
  Mais o `armazenamento/eventos.{c,h}` — log tecnico no cartao, que nao e prova.

  **Provado em hardware**, `COL-ESP32-02`: arranca com o dia ja selado e
  continua a gravar em `seq=3329`, sem o `"nada mais se grava nele"` em lado
  nenhum do log. `docs/provas/2026-08-02-partes-encadeadas/`.

  **354 testes** de host, build do alvo SUCCESS. **As seis tasks foram
  reprovadas na primeira revisao, todas**, e em todas o defeito estava no codigo
  que o PLANO fornecia — nao no trabalho de quem executou. Os dois piores, os
  dois achados por mutacao e nunca pelos testes que vinham com o codigo:
  o `arquivo_abrir` devolvia sucesso **depois de apagar duas linhas assinadas do
  cartao**, e uma segunda falha de gravacao na mesma iteracao reabria o portao
  da config a meio do dia, criando um segundo arquivo para o mesmo dia e
  deixando o primeiro orfao sob um nome que a varredura nunca mais forma.

  Fica em aberto, e esta acima em `## Pendente`: a placa deixou de emudecer mas
  ainda **nao sabe dizer que emudeceu** (`"gravando": false`), e o teto de 99
  partes reintroduz o mesmo silencio num reinicio em ciclo.

- 2026-07-30 — **O coletor produz prova** (ramo `feat/coletor-produz-prova`).
  A ligacao entre `coleta.c`, `config_agente`, `arquivo` e `assinador`. Antes
  disto o `nm` do `firmware.elf` mostrava `arquivo_*`, `assinador_*` e
  `formato_encadear` todos deitados fora pelo `--gc-sections`, porque ninguem os
  chamava; agora estao la e sao chamados a cada leitura.

  **Criterio de aceitacao, cumprido:** um `.txt` selado pelo LACO DE PRODUCAO,
  tirado da placa `COL-ESP32-02` e passado pelo `ingestao/validador.py` real no
  hub — `valido`, `motivo: None`, **318 linhas** (leituras) e **0** (alarmes,
  selado na mesma, que e a prova positiva de monitorizacao que o contrato exige
  todos os dias).

  O que a costura resolveu, e que estava escrito nas revisoes anteriores:
  instantaneo da config em vez de alias e congelado enquanto o dia esta aberto;
  selar antes de virar o dia; varrer `.parcial` orfaos no arranque; fechar os
  descritores ANTES de o cartao ser desmontado (gancho novo
  `armazenamento_ao_desmontar`); nao selar nem alarmar sem identidade do
  cadastro; recusar config de outro `coletor_id`; batimento em microssegundos e
  nao em ciclos; `intervalo_leitura_s` a mandar no ritmo da LEITURA sem congelar
  o ritmo do ECRA. Tudo continua na tarefa `coleta`, que e o que serializa o SPI
  e o expansor do CS.

  Tambem aqui: o `assinador_iniciar()` **nunca era chamado** no `main.c`. Sem
  ele as outras tres funcoes do modulo devolvem -1 e nenhum arquivo chegava a
  ser criado — o `arquivo_abrir` precisa do fingerprint e do `hdr_sig` logo na
  primeira linha do cabecalho.

  **A revisao fechou mais quatro por cima disto**, e o primeiro era critico:

  1. **O congelamento do instantaneo estava preso ao `s_arquivando`.** O
     `largar_arquivos()` poe-no a zero em tres sitios que NAO sao a viragem do
     dia — cartao desmontado e as duas falhas de gravacao — portanto UM fsync
     falhado a meio do dia abria a porta a uma config nova. Com outro `hub_id`
     isso criava um segundo `.parcial` para o mesmo dia, cadeia a recomecar em
     seq=1, e o primeiro ficheiro — cheio de linhas assinadas — ficava com um
     nome que a varredura nunca mais consegue formar. Agora prende-se ao DIA
     (`s_cfg_dia`).
  2. **Uma selagem falhada, ou o cartao a sair, deixavam a varredura de orfaos
     carimbada como feita** para o resto do arranque, com a data de ontem ja
     esquecida pelo `preparar()`. O `s_varreu_orfaos` volta a zero nos dois
     caminhos.
  3. **O `timezone_offset` chegava ao cabecalho assinado mas nao ao relogio**
     (o `relogio.c` tem o fuso fixo). Um cadastro `-05:00` produzia um ficheiro
     com cabecalho a -05:00 e 300 linhas a -03:00 — e o validador, sendo
     puramente criptografico, ACEITAVA-O. Recusado a entrada ate o relogio
     aprender o fuso.
  4. **O `mqtt_coletor_id()` carimbava o id de compilacao se o NVS nao
     abrisse**, e o comentario que dizia porque e que isso nao acontece nomeava
     o `ui_iniciar()`, que nao faz `nvs_flash_init` nenhum — quem o faz e o
     `assinador_iniciar()` que esta catorze linhas acima no main.c. Corrigidos
     os dois: o latch e o comentario.

  E, apanhado na propria bancada ao re-fazer a aceitacao: o `s_dia_recusado`
  guardava "este dia ja esta selado", mas isso e um facto sobre um NOME de
  ficheiro, e o nome vem dos ids. Identidade nova, nome novo — a recusa tinha de
  cair, senao o coletor ficava calado ate a meia-noite por causa de um ficheiro
  que ja nao era o dele.

  **215 testes de host**, 20 novos. Os 14 do `test_coleta_arquivo` sao a
  primeira cobertura que o `coleta.c` alguma vez teve, e foi exactamente onde os
  dois defeitos caros viviam: o `manter_arquivo` e uma funcao pura de cinco
  entradas e nunca precisou de placa. 5 mutacoes, cada uma a derrubar o teste
  pretendido.

- 2026-07-30 — **T11: agente de configuracao** (ramo `feat/agente-config`).
  `src/rede/config_agente.{c,h}` + `test/test_config/` (55 testes de host) +
  cJSON 1.7.18 vendorizado em `src/vendor/cjson/` (copiado do proprio pacote do
  ESP-IDF, para o host e o alvo nao divergirem de versao; excluido do glob do
  `src/CMakeLists.txt`, que passou a pedir o componente `json`).

  **O esquema da mensagem NAO e o do plano.** O do plano era uma proposta e nao
  tinha produtor nenhum. O que ficou espelha o dict que o serializador do Odoo
  ja monta por canal (`map`/`faixa_*`/`filtro` presentes so conforme os flags,
  `calibracao` sempre, `area_id`/`tipo_medida` podendo ser `null`, `registro`
  ignorado), para que o `api/config_publisher.py` por coletor seja uma
  transformacao pequena. Escrito por extenso em `config_agente.h` e em
  [docs/ARQUITETURA.md §5.1](docs/ARQUITETURA.md), com o nome do ficheiro Python
  que tem de o produzir.

  **A parte que interessa e a validacao, nao o parse.** Os quatro ids entram no
  cabecalho canonico de um ficheiro que a seguir e assinado E formam o nome do
  ficheiro no cartao: um `\n` forja uma linha de cabecalho dentro da regiao
  hasheada, um `..` escreve prova no caminho de outro coletor. Todos os campos
  de texto passam pelo `formato_identificador_valido`; os quatro ids passam
  ainda pelas regras do `validar_segmento_path`. Nada e truncado — campo que
  nao cabe recusa a config inteira, e mais de 16 canais tambem (canal cortado
  em silencio e sensor que deixa de ser registado sem sinal).

  **Divergencia de assinatura face ao plano:** `config_salvar_nvs` leva
  `(const config_t *, const char *json, size_t len)` e nao so a struct. Grava-se
  o **JSON cru** (plano) e o texto cru nao esta na struct; as alternativas eram
  metê-lo la (config_t ja tem 4 968 B) ou guardar um ponteiro pendurado num
  estatico. Cru tambem tem uma propriedade que a struct nao tinha: no arranque
  seguinte volta a passar pela MESMA validacao.

  **42 testes e 30 mutacoes na primeira volta, cada uma isolada e revertida** (script no
  scratchpad da sessao). Todas derrubaram exactamente os testes previstos e
  nenhum outro. **Tres coisas so a mutacao apanhou**, todas corrigidas:
  (1) `test_payload_acima_do_tecto` passava por o payload gigante ser invalido
  por outra razao — passou a ser uma config valida so comprida;
  (2) os testes de "tipo errado" estavam nos quatro ids, onde o valor cai na
  mesma pela regra do segmento vazio — mudaram para campos de canal;
  (3) `test_lixo_nao_substitui_a_vigente` nao conseguia falhar: o `nova`
  estatico guardava a ultima config boa e o mutante copiava-a de volta. Raiz
  corrigida no codigo, nao no teste — o `memset` do `config_parse` passou a
  correr ANTES do parse, portanto `saida` fica zerado em qualquer caminho de
  erro. Uma guarda (`cJSON_IsObject` no topo) foi **apagada** por a mutacao
  provar que nao mudava um unico resultado; o teste do caso ficou.

  **Ligado a producao:** `main.c` chama `config_agente_iniciar()` ANTES do
  `mqtt_iniciar()` (a config e retida — registar o callback depois perdia a
  unica entrega), e o batimento de status passou a publicar a `config_version`
  verdadeira em vez de `0` fixo. Confirmado no ELF com
  `xtensa-esp32s3-elf-nm`: `config_parse`, `config_aplicar`, `config_salvar_nvs`,
  `config_carregar_nvs`, `config_agente_iniciar` e `ao_config` **estao no
  firmware** — ao contrario dos `arquivo_*`/`assinador_*`, que o
  `--gc-sections` continua a deitar fora por nao terem chamador.
  Custo: **9 936 B de BSS** (dois `config_t` estaticos) e ~2,5 kB de texto.
  182/182 no host, `pio run -e coletor` SUCCESS (RAM 51,7%, Flash 20,4%).

  **Revisao (2026-07-30): DOIS defeitos criticos, ambos corrigidos, e os dois
  eram do que esta a VOLTA do parse e nao do parse.** A validacao em si passou
  sem furos (as dez strings alcancaveis passam todas pelo
  `formato_identificador_valido`, e a verificacao corre sobre a string
  DESCODIFICADA, portanto uma quebra de linha ESCAPADA em JSON (`\n` dentro das
  aspas) tambem e apanhada; os quatro
  ids de caminho foram conferidos contra o `validar_segmento_path` real do
  servidor e batem certo).
  (1) **200 bytes de `[` num topico retido reiniciavam a placa em ciclo.** O
  cJSON recursa uma moldura por nivel e nao precisa de fechar nada; a moldura
  sao ~64 B no xtensa e o handler corre na tarefa do esp-mqtt, que tem 6144 —
  panico, reinicio, e como a mensagem e RETIDA o broker reentrega-a a cada
  reconexao. Ou seja: um interruptor de desligar o coletor, ao alcance de quem
  publique no topico, com a recolha de prova parada. Fechado com uma varredura
  de profundidade (maximo 8; o esquema mais fundo tem 5) ANTES do cJSON.
  (2) **Qualquer config acima de ~980 bytes nunca chegava a aplicar-se, em
  silencio.** O buffer de entrada do esp-mqtt sao 1024 B e o
  `MQTT_EVENT_DATA` chega PARTIDO acima disso; o handler tratava cada pedaco
  como payload inteiro. Quatro canais bastavam. O `CONFIG_JSON_MAX` de 8 kB era
  inalcancavel — o tecto real eram dois canais, e uma config de bancada de dois
  canais funciona lindamente, que e porque isto ia ate ao cliente. Fechado com
  `buffer.size = CONFIG_JSON_MAX + 512` (e `out_size` explicito, senao segue o
  `size`) mais uma guarda que DESCARTA E GRITA em vez de recusar em silencio.
  Cinco correccoes menores no mesmo lote: gama no `cert_ver` (o cast de 1e30
  era UB e dava -2147483648 numa coluna assinada), forma `[+-]HH:MM` no
  `timezone_offset` (o validador do servidor nao confere formato nenhum no
  cabecalho, portanto "BANANAS" selava um dia sem ancora de tempo),
  `isfinite()` em todos os numeros, `ch` repetido recusado, e a leitura do SD
  tirada de dentro do handler de eventos do MQTT.
  Mais 12 testes e 13 mutacoes (**55 testes, 43 mutacoes**), e duas fronteiras
  que so a mutacao expos: `>= max` trocado por `> max` sobrevivia ao teste de
  campo comprido (79 caracteres nao chegam a fronteira — agora ha 47 aceite e
  48 recusado, e 48 sob o mutante entornava 49 bytes para dentro do `hub_id`,
  onde o ASan nao ve), e o contrato do memset nao tinha teste nenhum.

  **O que NAO faz, de proposito:** a coleta continua com a tabela fixa e os
  limiares inventados — ver "Deixado em aberto pela T11" em Pendente.

- 2026-07-29 — **T8: arquivo diario assinado no SD, com retomada e reparo de
  cauda** — `src/armazenamento/arquivo.{c,h}`, `test/test_target_arquivo/`.
  Junta o formato congelado (T1-T3) a identidade do aparelho (T7) em cima do
  FatFs: `.parcial` com cabecalho canonico + `# hdr_sig:`, uma linha assinada
  por leitura com `fsync`, rodape selado e `rename` para `.txt`.
  `formato_encadear` deixou de ser `static` e entraram
  `FORMATO_LINHA_MAX`/`FORMATO_RODAPE_MAX`/`FORMATO_HASH_HEX` em `formato.h`
  (o proprio plano da T8 pedia `char linha[512]`, que e curto: o maximo e 577).
  **Divergencia deliberada** do `hub/arquivo_diario.py`: a retomada reconfere
  cada linha e trunca a partir da primeira divergente, em vez de confiar no
  ficheiro. 7/7 no alvo, 140/140 no host (16 deles novos, do arquivo.c a
  correr NO HOST — ver abaixo).
  **Prova que conta:** um `.txt` de tres linhas selado pela placa passou pelo
  `ingestao/validador.py` real — `status_validacao: valido`. Duas mutacoes com
  6/6 verde foram recusadas pelo validador (semente tirada do cabecalho ja com
  o `hdr_sig`; assinar o hash anterior), o que confirma que **nenhum teste
  local prova o formato**. O arquivo de **alarmes com zero eventos** — que o
  contrato exige todo dia como prova positiva de monitorizacao — tambem foi
  selado e validado (`valido`, `total_eventos: 0`, hash_final = a propria
  semente). Receita em `docs/BUILD.md`.

  **Revisao (2026-07-30):** QUATRO defeitos criticos, todos corrigidos e todos
  com teste de host novo. Os tres primeiros tinham a mesma raiz no
  `arquivo_reparar_cauda`:
  (1) um arquivo de ZERO linhas dobrava o proprio rodape para dentro do
  cabecalho canonico e envenenava a semente — sem queda de energia nenhuma, era
  o arquivo de alarmes sem eventos a ser selado duas vezes; (2) um `.parcial`
  rasgado a meio da criacao era retomado como saudavel, ou semeando sobre um
  cabecalho que nao existia ou engolindo a primeira linha; (3) um `.parcial` de
  zero bytes bloqueava o dia inteiro para sempre. O quarto nasceu da correccao
  do proprio `
`: a rejeicao corria ANTES do ramo do cabecalho, e la o `
` e
  inofensivo (fica dentro da regiao hasheada dos dois lados) — um `
` num
  campo de config que ninguem valida apagava um dia inteiro de leituras
  assinadas, a cada reabertura, com o `arquivo_abrir` a devolver 0. Daqui saiu
  a regra que o modulo passou a seguir: **nunca apagar um ficheiro que nao se
  consegue provar que nao vale nada** — um `.parcial` ilegivel vai para
  `<nome>.corrompido`. A licao maior:
  **`src/armazenamento/arquivo.c` passou a compilar tambem no `env:native`** —
  e uma maquina de estados de texto, e os tres bugs reproduziam-se em segundos
  sem placa.

- 2026-07-29 — **Manual de seguranca e conformidade para o cliente** —
  `docs/SEGURANCA-E-CONFORMIDADE.md`. Documento tecnico-comercial: hash
  encadeado (SHA-256) e assinatura ECDSA P-256 por linha explicados em
  linguagem acessivel, mapa de onde cada dado esta protegido, diferenciais
  frente a concorrentes (assinatura por linha nao por dia, arquivo de
  alarme selado mesmo com zero eventos, prova independente de rede),
  tabela de conformidade (RDC 15, principios de 21 CFR Part 11/GxP,
  ISO 17025) e secao de qualificacao IQ/OQ/PQ (testes por mutacao, CRC de
  tela como evidencia objetiva, validador externo independente). Termina
  com tabela de transparencia — o que ja esta implementado/testado vs
  roadmap (T8, T16, T11), para nao vender o que ainda nao existe.

- 2026-07-29 — **Manual do usuario do painel** — `docs/MANUAL-USUARIO.md`.
  Guia para tecnico/operador (nao para quem mexe no firmware): dashboard,
  gaveta, coluna/esteira de alarmes, detalhe do sensor, historico, diagnostico,
  configuracao (PIN, WiFi, chave publica) e buzzer, cada um com passo a passo
  e capturas ja existentes em `docs/capturas/`. Tabela final de "situacoes
  comuns" cobre offline, sem cartao SD, sem WiFi/MQTT, sem sensores.

- 2026-07-29 — **T7 — Assinador ECDSA P-256 com chave no NVS** (ramo
  `feat/assinador-ecdsa`). `src/crypto/assinador.{c,h}`: chave P-256 gerada no
  primeiro boot e persistida em `"coletor"/"ec_priv"`, assinatura DER+base64,
  PEM da publica e fingerprint SHA-256 em hex maiusculo com `:`.

  **O detalhe que decide tudo:** assina-se `SHA256(os 64 caracteres ASCII do
  hex)`, nao os 32 bytes que eles representam — e o que o servidor faz
  (`contrato/identidade.py` chama `assinar(chave, hash_hex.encode())`).
  Assinar os bytes crus da uma assinatura bem formada que o servidor recusa, e
  **nenhum dos 7 testes de Unity apanha isso** (medido: com essa mutacao os 7
  passam). So a verificacao cruzada com o Python apanha. Verificado na Pi:
  `verificar_assinatura` OK sobre `hash_hex.encode()`, `InvalidSignature` sobre
  os 32 bytes crus, e fingerprint identico byte a byte.

  **`CONFIG_MBEDTLS_ECDSA_DETERMINISTIC=y`** (default do ESP-IDF): o nonce vem
  do RFC 6979, portanto duas assinaturas do mesmo hash sao IGUAIS. Nao e bug —
  e o que remove o modo de falha catastrofico de um RNG morto ao arranque. O
  teste afere isso: iguais para o mesmo hash, diferentes para hashes diferentes.

  Primeiro teste deste repositorio a correr **no alvo**
  (`test/test_target_cripto`, 10 testes). O que foi preciso para o
  `pio test -e coletor` funcionar esta em [docs/BUILD.md](docs/BUILD.md),
  junto com a receita da verificacao cruzada.

  **A revisao encontrou tres caminhos que destruiam a chave, todos fechados:**
  o `nvs_flash_erase()` no ramo de erro do `ui_config.c` e do `wifi.c` (o
  namespace `"coletor"` passou a guardar a identidade, e um PIN esquecido
  custa 10 segundos enquanto a chave nao se recupera); uma chave CORROMPIDA
  ser indistinguivel de AUSENTE (o NVS colapsa CRC errado em `NOT_FOUND`) e a
  resposta ser gerar outra por cima — agora ha o marcador `"ec_gen"` e o modulo
  RECUSA-SE, com `ASSINADOR_ERRO_IDENTIDADE_PERDIDA`; e o `assinador_iniciar`
  libertar a chave a funcionar antes de saber se a nova carregava. Ha tambem
  uma trava (`CONFIG_MBEDTLS_THREADING_C` esta desligado) e os buffers com o
  DER privado sao zerados, senao um panico embarcava a chave no coredump.

- 2026-07-29 — **T3 — Linha de alarme e rodape selado** (ramo
  `feat/contrato-arquivo-assinado`, `a8f8e05` + revisao em `90ebb3f`). `formato_linha_alarme` (travessao
  "\xE2\x80\x94" quando `tem_min`/`tem_max` a zero, mesma validacao de
  sensor_id/area_id de `formato_linha_leitura`) e `formato_rodape`
  (`total_linhas`/`total_eventos`, `hash_final`, `assinatura`) em `formato.c`.
  Nenhum `.c` novo — nao mexeu no `build_src_filter`.
  **Desvio ao plano:** teste em `test/test_formato_alarme/` (diretorio
  proprio), nao em `test/test_formato/` — esse ja tem `main()` proprio e um
  segundo dava erro de link. `test_formato_alarme` acrescentado ao
  `test_ignore` do `[env:coletor]`.
  **Repetiu o defeito da Task 2 antes de existir:** o plano escrevia
  `novo_hash` por `encadear()` ANTES de confirmar que `saida` cabia — mesma
  ordem que a revisao da T2 corrigiu em `formato_linha_leitura`. Aplicada a
  mesma forma aqui: confere `(size_t)n + 66 > max` antes de chamar `encadear`.
  **13 testes de host** (`test_formato_alarme`, o 13.º acrescentado na
  revisao — ver abaixo), fixtures geradas correndo o `contrato/formato.py`
  real (nao inventadas): cabecalho/seed, linha simples, limite ausente nos
  dois sentidos (min ausente/max presente e o inverso), ambos os limites
  ausentes, par encadeado (hash da primeira linha alimentando a segunda),
  rodape com `total_linhas`, `total_eventos` e `total=0`. Suite completa
  apos a revisao: **117/117** (`pio test -e native`).
  **Verificado por mutacao, cada uma isolada e revertida:** `+66` trocado por
  `+65` (derruba so a fronteira, retorno mente sobre o comprimento) e por `+67`
  (derruba so a fronteira, rejeita um buffer que cabia); guard de
  sensor_id/area_id apagado (derruba so os dois testes de rejeicao); logica do
  travessao ignorando `tem_min`/`tem_max` (derruba so os dois testes de limite
  ausente); `>=` trocado por `>` no `formato_rodape` (derruba so a fronteira do
  rodape). Nenhuma mutacao derrubou testes fora do alvo.
  **Deviation 9, nao corrigido nesta task:** `fmt_valor`/`fmt_coef` continuam a
  devolver `void` e truncar em silencio para `lmin[32]`/`lmax[32]`. Como
  `limite_min_vigente`/`limite_max_vigente` vem de config empurrada pelo Odoo
  (nao do ADC), o tecto de exposicao (`|v| >= 1e30`) e mais realista aqui do
  que na leitura — mas ainda e um cenario de configuracao errada, nao de
  operacao normal. Avaliacao: resolver antes da T8 escrever ficheiros reais e
  desejavel mas nao urgente — o corte certo (devolver `int`) muda uma
  assinatura dada pelo plano em duas tasks (T2 e T3) de uma vez, portanto fica
  como item unico de escopo em vez de duas correcoes separadas. Ver a entrada
  ja registada acima em "Apanhado na revisao de qualidade da T2".
  **Follow-ups da revisao de qualidade, aplicados no mesmo commit da revisao:**
  o `+66` existia duplicado entre `formato_linha_leitura` e
  `formato_linha_alarme` — extraido para `selar()` (`formato.c`), um so
  guard, verificado que os mutantes `+65`/`+67` continuam a derrubar AS DUAS
  fronteiras (leitura e alarme) a partir da constante unica; os tres testes
  de `formato_rodape` nao tinham proveniencia do Python — ganharam o
  comentario com a chamada exacta a `montar_rodape`; faltava o par
  `tem_min=0`/`tem_max=1` (so o inverso estava coberto) — adicionado com
  fixture gerada pelo Python real; `snprintf(buf, n, "\xE2\x80\x94")` passava
  o travessao como formato — trocado por `snprintf(buf, n, "%s", "\xE2\x80\x94")`;
  comentarios do `formato.h` reorganizados (convencao de retorno num sitio
  so, `formato_hash_seed` documentada quanto a nao incluir `hdr_sig`,
  `formato_rodape` documentada quanto a deixar `saida` truncado no `-1` —
  ao contrario das duas funcoes de linha — e quanto a nao validar os tres
  campos por serem sempre gerados pelo proprio firmware). Suite final:
  **117/117.**

- 2026-07-29 — **T1 — SHA-256, base64 e cabecalho canonico** (ramo
  `feat/contrato-arquivo-assinado`, `c9394d5` + revisao em `a24645a`,
  memory-safety e lacunas de validacao do base64 apanhadas em revisao).
  SHA-256 vendorizado de
  `B-Con/crypto-algorithms` (dominio publico) com `sha256_hex`; base64 escrito a
  mao (`base64_encode`/`base64_decode`, alfabeto padrao com `=`); `formato.c`
  produz o cabecalho canonico e a seed da cadeia (`formato_hash_seed`)
  byte-a-byte iguais ao `contrato/formato.py` de referencia — fixtures do teste
  geradas correndo o Python real, nao inventadas.
  **8 testes de host** (`test_formato`), 4 do cabecalho/seed do plano + 4 de
  base64 que o plano nao pedia (round-trip e vetores RFC 4648): um par
  encode/decode sem teste e exactamente o que apodrece ate a T7 (assinaturas)
  precisar dele.
  **Verificado por mutacao:** byte alterado no cabecalho, byte alterado na
  tabela de constantes do SHA-256, alfabeto do base64 trocado, verificacao de
  `|` removida, e ramo "alarmes" forcado a incluir `dia_anterior_hash_final` —
  as cinco mutacoes derrubaram o teste esperado e nenhuma outra.
  Nao implementado (fora de escopo desta task): `fmt_num`, linha de leitura,
  linha de alarme, rodape — ficam para T2/T3.

- 2026-07-29 — **Aviso de cartao ausente e buzzer no DO0**
  ([spec](docs/superpowers/specs/2026-07-29-aviso-sd-e-buzzer-design.md),
  [plano](docs/superpowers/plans/2026-07-29-aviso-sd-e-buzzer.md)).
  Deteccao do cartao nos dois sentidos (`armazenamento_reavaliar`: CMD13 para a
  saida, tentativa de montagem para a entrada — nao ha pino de deteccao nesta
  placa); faixa vermelha na `lv_layer_top()`, que e o que a faz sobreviver as
  telas cheias; a barra e o diagnostico deixam de mostrar `0 MB` para cartao
  ausente, que se lia como cartao CHEIO — o problema oposto; buzzer no DO0 com
  padroes distintos por ritmo, silencio por politica do sensor (B/C, default B,
  vem do Odoo com a T11), e o alarme de sistema que nao se cala.
  Modulo puro `aviso/padrao.c` com **77 testes de host**, todos verificados por
  mutacao da implementacao.
  **Confirmado no hardware pelo Afonso:** cartao fora -> mensagem aparece;
  cartao dentro -> mensagem sai; buzzer com a polaridade corrigida.
  **O que so a medicao apanhou:** o ciclo de coleta NAO corre a 1 Hz (com o
  RS-485 mudo cada leitura espera o timeout), portanto a sonda de "5 ciclos"
  dava perto de 30 s — passou a contar microssegundos; o trio ocupa 500 ms e nao
  600, porque tres bipes tem dois intervalos; e a saida e open-drain, portanto o
  nivel estava invertido e o buzzer fazia "tres bipes de silencio".
  **Fora de escopo, registado:** marcar a telemetria como "sem lastro" sem
  cartao (T10) e o `politica_silencio` vindo do Odoo (T11).

- 2026-07-28 — **Botao "Zerar CRC" no diagnostico.** Pedido do Afonso: poder
  avaliar uma intervencao no barramento sem os erros de ontem por cima.
  **E uma linha de base, nao um reset.** O contador nao e da UI — chega no
  `ui_diag_atualizar` e a prazo e o leitor Modbus da T9 quem o mantem. Hoje
  simplesmente NAO HA contador para reiniciar, portanto a UI guarda quanto ja la
  estava (`base_crc` por linha) e mostra a diferenca.
  **Correccao ao que escrevi primeiro:** justifiquei isto com "apagar destruia
  evidencia que o arquivo precisa", e isso e falso — o CRC nao aparece em coluna
  nenhuma do arquivo, nem de leituras nem de alarmes, e nada o persiste. O
  Afonso confirmou depois que estes contadores sao de RAM e morrem no reboot.
  A decisao continua certa, mas pela razao mais simples: nao ha dono a quem
  pedir o reset ate a T9 existir. Ver a nota na T9.
  O botao passa a dizer `Zerado 14:32` depois de premido, porque um "0" sem a
  sua janela le-se como "este barramento esta limpo" quando quer dizer "limpo
  nos ultimos dois minutos" — um numero sem janela nao e uma medicao. A janela
  ficou no botao e nao no cabecalho da coluna por medida: "Erros CRC (14:32)"
  pede ~260 px numa coluna de 190, e o `lv_table` quebra a linha em vez de
  truncar.
  Se o contador cru DESCER abaixo da base, quem conta reiniciou e a base deixa
  de valer — mostra-se o cru, em vez de um numero enorme por underflow.
  A cor amarela passa a olhar para o valor MOSTRADO: a zeros, uma coluna amarela
  diria que ha problema onde a janela nova ainda nao viu nenhum.
  Verificado no vidro: `docs/capturas/diag-crc-antes-de-zerar.png` (49 erros no
  endereco 3) e `diag-crc-a-recontar.png` (18 novos, 45 s depois de zerar) — o
  que prova o que interessa, que a contagem recomeca em vez de congelar.

- 2026-07-28 — **Tela de historico de alarmes**
  ([spec](docs/superpowers/specs/2026-07-28-ui-historico-alarmes-design.md),
  [plano](docs/superpowers/plans/2026-07-28-ui-historico-alarmes.md), ramo
  `feat/historico-alarmes`).
  Anel de 50 episodios em RAM (`ui_historico_dados.{c,h}`, **26 testes de host**,
  todos verificados por mutacao da implementacao) e a tela (`ui_historico.c`), no
  item `Alarmes` da gaveta — que era o `Historico` registado como futuro. Uma
  linha por episodio: sensor, limite MAX/MIN, entrada com data, saida ou "em
  curso", duracao e reconhecimento.
  Alimentado por dentro do `ui_alarme_mostrar`/`ui_alarme_esconder`, que ja
  faziam a deteccao de borda — a esteira e o historico leem o mesmo sinal no
  mesmo instante e nao podem discordar (decisao D4 do spec).
  `ui_atualizar_status` ganhou um parametro `dia`: a UI nao tinha data nenhuma, e
  sem ela "14:03" nao distingue ontem de hoje.
  **Quatro estados verificados no vidro** (toque injectado + captura):
  `docs/capturas/historico-cheio.png` (50 de 61, ambos os limites, ambos os
  estados de reconhecimento, uma linha "em curso" vinda de um alarme real, e um
  episodio aberto antes do primeiro tick do relogio a mostrar `--/-- --:--` em
  vez de uma celula vazia), `historico-fim-da-lista.png` (as linhas de 27/07 com
  a sombra ja apagada) e `historico-vazio.png`.
  **Nove defeitos apanhados por revisao, e a maioria eram do plano, nao do
  codigo:** o guard que "protegia" a duracao e destruia o calculo correcto da
  volta do relogio; fechar sem hora a escrever o sentinela de "em curso" e criar
  episodios eternos; reconhecer a apagar o proprio reconhecimento quando o
  relogio falha; o historico a partir de um instante diferente do da esteira
  depois de um reboot; abrir fora do teste de capacidade mas fechar dentro dele,
  registando entradas sem nunca registar saidas; e as larguras das colunas, que
  nao cabiam porque o `pad_hor` do tema queima 216 px em seis colunas.
  **Pendente:** ler o arquivo do SD (T8) e a janela deslizante com carregamento
  por scroll. O rodape com contagem ja nasce a preparar-lhes o sitio.

- 2026-07-28 — **Idade da leitura passa a ser a idade do VALOR, nao da tentativa.**
  `ui.c` ja guardava o valor e o historico atras de `status == "ok"`, mas escrevia
  o `atualizado_ms` fora desse teste — uma leitura descartada reiniciava o relogio.
  Dai `atualizado ha 1 s` ao lado de `Dispositivo: sensor_offline`, com o numero
  no vidro a ser o ultimo bom, de ha minutos. A atribuicao mudou para dentro do
  ramo, o que e a correccao inteira: uma linha.
  Verificado no hardware: `docs/capturas/t11-offline-idade-cresce.png` (18 s e a
  subir, valor a cinzento) e `t11-offline-idade-reinicia.png` (volta a 0 s
  quando o dispositivo responde outra vez).
  `ui_mock.c` derruba agora o `CAM-01` 20 s em cada 45 — o mock so produzia "ok"
  e o caminho de offline nunca era exercitado.

- 2026-07-28 — **Rodape do carrossel deixa de se adiantar a animacao.**
  `ir_para_pagina` escrevia o `n/m` antes de a animacao do `lv_tileview` acabar,
  e o indicador anunciava uma pagina cujo conteudo ainda nao estava no vidro
  (rodape `3/3` sobre a pagina 2). Removida essa escrita: quem escreve passa a
  ser so o `ao_mudar_pagina`, que o tileview dispara no SCROLL_END e que serve
  tanto o carrossel automatico como o dedo. Fica a atrasar em vez de a
  adiantar-se — um indicador atrasado concorda com o que se ve, um adiantado
  mente.
  Verificado nas tres paginas e depois de um arrasto manual
  (`docs/capturas/carrossel-rodape-1-de-3.png`); o risco real da mudanca era o
  rodape deixar de actualizar, e nao deixa. **O instante da animacao em si nao
  foi capturado** — dura uns quantos quadros e a captura leva 1,06 s, portanto a
  prova e por construcao (ja nao ha nenhuma escrita antes do fim do scroll) mais
  a ausencia de regressao.

- 2026-07-28 — **Densidade 12: `sensor_id` deixa de encostar ao estado.**
  Decisao do Afonso: trunca o id. Cede o id e nao o estado porque o id
  recupera-se (o tile abre no detalhe, e a coluna de alarmes leva o nome
  inteiro), enquanto ABAIXO/ACIMA abreviado perdia a direccao da violacao — que
  e a informacao que faz alguem agir. A largura e **medida** contra o que o
  estado ocupa no momento, nao uma reserva fixa: o estado tanto e vazio como
  `ACIMA` como um status cru tipo `sensor_offline`, e reserva fixa ou
  desperdicava no caso comum ou continuava a encostar no pior.
  **`LV_LABEL_LONG_MODE_DOTS` sozinho nao trunca** — mantem o TAMANHO do objecto,
  e com a altura em auto o rotulo cresce para baixo, parte o id em duas linhas e
  empurra o valor. So funciona com a altura fixada numa linha. Apanhado na
  primeira captura; um build SUCCESS nao teria mostrado nada.
  `ui_mock.c` ganhou um `CAM-EXPEDICAO-06`: com todos os ids a seis caracteres o
  truncamento nunca era exercitado e o defeito so apareceria em campo, com o
  nome que o cliente escolhesse.
  Verificado no hardware, incluindo o pior caso (id longo AO LADO do estado, com
  a coluna de alarmes aberta): `docs/capturas/t11-densidade12-truncado.png` e
  `t11-densidade12-truncado-com-alarme.png`.
  **Efeito colateral aceite pelo Afonso:** `AMB-03` em alarme le-se `AMB...` — o
  truncamento come a parte que identifica. Recuperavel na coluna de alarmes ao
  lado. Se em campo incomodar, as saidas sao encurtar o estado ou empilhar id e
  estado em duas linhas.

- 2026-07-28 — **Diagnostico: tabela do barramento passa a anunciar-se.**
  Decisao do Afonso: fica scroll, porque o Modbus RTU enderecai ate 247 escravos
  e nenhuma altura de tabela cobre o caso geral — o que estava mal nao era a
  rolagem, era ela ser invisivel.
  Tres mudancas em `ui_diag.c`: (1) `MAX_ENDERECOS` de 8 para **32** — 8 era um
  numero inventado que DESCARTAVA em silencio o 9.º endereco em diante, e 32 e o
  tecto fisico de um segmento RS-485 sem repetidor (384 bytes de RAM);
  (2) contagem no titulo (`DIAGNOSTICO - 8 enderecos`), que e a unica forma de a
  tela dizer quantos existem quando so mostra quatro — fica `DIAGNOSTICO` seco
  com zero, que no arranque leria como avaria e nao como varredura por chegar;
  (3) sombra a desvanecer no rodape da tabela, irma e nao filha (como filha
  rolava com o conteudo e sumia quando era precisa), que se apaga sozinha ao fim
  da lista via `lv_obj_get_scroll_bottom`, ja descontado o `scroll_y`.
  `ui_mock.c` passou de 3 para 8 enderecos: com tres a tabela nunca enchia e o
  transbordo ficava por exercitar — a captura da T11 precisou de uma edicao a
  mao para o ver.
  **Tres estados verificados no hardware** (toque injectado + captura):
  topo com sombra (`docs/capturas/diag-8-enderecos-anunciado.png`), fim da lista
  sem sombra (`diag-8-enderecos-fim-da-lista.png`), e o regresso ao topo com a
  sombra de volta.

- 2026-07-28 — **Escorregamento do DMA do painel: resolvido na raiz.**
  `CONFIG_ESP32S3_DATA_CACHE_LINE_64B=y`, uma linha em `sdkconfig.defaults`.
  O conselho anda invertido na net porque depende do modo: **sem** bounce buffer
  32B e melhor (esp-idf#11675), **com** bounce buffer a Espressif manda 64B
  ("set to 64 Bytes when using the RGB Bounce Buffer mode", ESP-FAQ). A ISR de
  EOF copia PSRAM→bounce em blocos grandes e sequenciais; linha mais longa traz
  mais bytes por falha de cache.
  **Medido:** `desvio=-4` por janela → **0 acumulado em 83 janelas**, ja com
  `CONFIG_LCD_RGB_RESTART_IN_VSYNC` **desligado** — ou seja curado, nao mascarado
  (a rede de seguranca reinicia o GDMA a cada VBlank e falseava a propria
  metrica). `vsync` e `quadros` colados nos 39,0 Hz.
  **Confirmado no hardware pelo Afonso:** sem artefactos, imagem estavel,
  animacoes sem travamentos, toque com resposta rapida, deslize do carrossel
  limpo.
  **Duas coisas apanhadas pelo caminho:** (1) a primeira tentativa pareceu nao
  pegar porque o `sdkconfig.defaults` **e ignorado assim que existe o
  `sdkconfig.coletor`** — build SUCCESS, gravado, e a config nunca chegou ao
  binario; procedimento agora e apagar o `sdkconfig.coletor` e conferir o
  `.pio/build/coletor/config/sdkconfig.h`, que e o unico ficheiro que reflecte o
  que foi compilado (armadilha 4). (2) O boot loop do `LCD_RGB_ISR_IRAM_SAFE`
  ficou explicado: e o driver a recusar callbacks fora da IRAM com
  `ESP_ERR_INVALID_ARG`, o `ESP_ERROR_CHECK` a chamar `abort()`, e o backtrace a
  atravessar o LVGL so porque e de la que o registo e feito (esp-bsp#515). A
  flag nao da banda nenhuma — assunto fechado, nao voltar la.
  Armadilha 5 reescrita em [docs/ARMADILHAS-ESP32-LVGL.md](docs/ARMADILHAS-ESP32-LVGL.md).

- 2026-07-28 — **UI Task 11** — verificacao dos casos por exercitar e
  [docs/UI.md](docs/UI.md). Oito casos que cada task anterior tinha deixado de
  fora do seu caminho feliz, exercitados por alteracao temporaria do
  `ui_mock.c` (cinco gravacoes; mock revertido e confirmado por `git diff`).
  **Passam seis:** sensor offline mantem o ultimo valor em cinzento no tile e no
  detalhe; sensor sem limites poe travessao na faixa e esconde as linhas de
  limite sem o grafico partir; diagnostico com 8 enderecos recusa o nono e nao
  corta o bloco de rede; nome de ficheiro selado longo quebra linha mas o bloco
  tem folga medida para ~225 caracteres; a esteira **andou 432 px por tras da
  tela cheia** durante uma visita de 45 s ao diagnostico (medido com o ciclo
  esticado para 72 s de proposito, senao "andou" e "deu a volta" eram
  indistinguiveis); excursao abaixo do minimo desenha a curva por baixo da linha
  `min` com `ABAIXO DO MINIMO` por escrito. Densidades 6 e 12 recapturadas nas
  duas larguras de grade (784 e 624 px) — nada regrediu com a fonte de 96 px, e
  a troca de densidade em runtime (4 -> 6 -> 12) reconstroi sem reboot.
  **Falhou um, corrigido:** com zero sensores a mensagem "Sem sensores na
  configuracao" saia encostada ao canto superior esquerdo. O `lv_obj_center()`
  nao tinha efeito nenhum porque a pagina tem `flex flow` e o layout do LVGL 9
  reposiciona os filhos por cima do `align`. Passou a centrar-se pelo proprio
  flex (`lv_obj_set_flex_align`). Carrossel parado confirmado por CRC: duas
  capturas a 22 s dao a mesma imagem byte a byte.
  **Tres defeitos registados e nao corrigidos** (sao decisoes de desenho, e uma
  task de verificacao nao vira refactor): so 4 dos 8 enderecos visiveis sem
  rolar, colisao id+estado na densidade 12 estreita, e "atualizado ha N s" com o
  sensor offline. PNG em `docs/capturas/t11-*.png`.
  **Continua a precisar de um humano:** o espelhamento do digitalizador (a
  injecao usa um segundo `lv_indev_t` e nao toca no GT911), a legibilidade a
  distancia das quatro densidades, e o alvo de toque com luva.

- 2026-07-28 — **UI Task 10** — fonte de 96 px para a densidade 1 (design §3.1,
  plano T10). `src/ui/fonte_valor_96.c` gerado com `lv_font_conv` a partir da
  `Montserrat-Medium.ttf` que o proprio LVGL usa para as fontes embutidas, para o
  tipo de letra nao mudar ao trocar de densidade. **Custo: +17 892 bytes de flash**
  (936 168 -> 954 060), sendo 17 518 do `glyph_bitmap` no `firmware.map` — menos de
  metade do tecto de 40 KB. Dois cortes contra o `--symbols` do plano: as letras de
  unidade ficaram de fora porque o rotulo do valor so desenha `%.1f` e `--` (a
  unidade vive no rotulo da faixa, a 16 px) e custavam +18,6 KB de pixeis nunca
  pedidos; e `--no-compress` e obrigatorio porque `LV_USE_FONT_COMPRESSED` esta a 0.
  **Verificado por captura:** o digito passou de ~35 px para ~68 px — o dobro, como
  o spec pede para os 6+ m. Nenhum glifo em falta, e no caso estreito (624 px, com a
  coluna de alarmes) o numero continua a nao tocar em `ACIMA` nem na faixa.
  `docs/capturas/t10-densidade1{,-b,-c}.png`, `t10-densidade4.png`.
- 2026-07-28 — **UI Task 9** — tela de detalhe do sensor (design §6, plano T14
  step 1). `ui_detalhe.c` novo: tela cheia com `lv_chart` das ultimas 60 leituras,
  linhas de limite, `sensor_id`/area/valor/unidade, idade da leitura e estado do
  dispositivo. `ao_tocar_tile` deixou de ser stub. **Primeira tela cheia que nao e
  destino da gaveta** — abre por toque num tile, e quem abre entrega o sensor.
  **Verificado por toque sintetico e captura:** `TAP 210 145` com o carrossel
  congelado abre o CAM-05, que e o tile que estava debaixo do dedo; a curva e uma
  senoide continua, sem o salto que a leitura do buffer circular pela ordem do
  indice daria; 30 s depois a curva andou meio periodo para a esquerda e o buffer
  encheu, continuando sem costura no ponto de wrap. Sensor em alarme (AMB-03, 25.3)
  sai da faixa por cima da linha `max 25.0`, com o valor a vermelho e
  `ACIMA DO MAXIMO` por escrito. `< Voltar` devolve o dashboard e o carrossel anda
  passados os 15 s. PNG em `docs/capturas/t9-*.png`.
  **Ponto 7 (tile certo com a coluna de alarmes presente) PASSA:** com a coluna, a
  grade cai para 624 px e o tile 1 passa a acabar em x=323 em vez de x=400;
  `TAP 370 145` — que e o tile 1 na grade larga e o tile 2 na estreita — abriu o
  AMB-04, o vizinho certo. O aparente falhanco da primeira tentativa era do teste,
  nao do firmware: o alarme saiu entre a captura de referencia e o toque, a grade
  voltou a 784 px e x=370 passou a ser mesmo o tile 1. O ensaio final espera pelo
  FLANCO DE SUBIDA do alarme e reconfirma a coluna depois do toque.
  **Desvios ao plano:** (1) o plano produzia `ui_mostrar_detalhe(const char *)` no
  `ui.h`; ninguem de fora abre esta tela, e procurar o sensor por nome quando quem
  toca ja o tem em maos so acrescentava uma busca que pode falhar — ficou
  `ui_detalhe_mostrar(ui_sensor_t *)` no `ui_interno.h`; (2) o design diz
  "sparkline" e o plano diz `lv_chart` — ganhou o `lv_chart`, que e o que o plano
  pede e o que 800x480 comporta; (3) as linhas de limite nao sao series do grafico:
  no LVGL 9 a espessura da linha e estilo do `LV_PART_ITEMS`, partilhado por todas
  as series, e um limite com o mesmo peso dos dados disputava o olho. Sao dois
  `lv_obj` de 1 px a 60% de opacidade com o valor escrito na goteira
  (`max 25.0` / `min 15.0`), que tambem cumpre o "nada codificado so por cor";
  (4) sem marcas de eixo: o LVGL 9 tirou o `lv_chart_set_axis_tick`, e os limites
  rotulados ja dao a escala.

- 2026-07-28 — **UI Task 8** — tela de configuração/provisionamento (design §6,
  plano T14 step 4). `ui_config.c` novo: tela cheia com duas fases — PIN de 4
  dígitos (`lv_buttonmatrix`, campo mascarado a asteriscos, PIN em NVS
  `coletor`/`pin_ui`, default `0000` com aviso amarelo enquanto for o de fábrica)
  e, só depois, os campos (`lv_textarea` para SSID, senha WiFi, host/porta do
  broker, `coletor_id`, utilizador e senha FTP) com `lv_keyboard` que aparece ao
  toque. Botão "Chave publica" com `lv_qrcode` do PEM e fingerprint em texto
  grande. Aviso obrigatório do §5.2 (credencial FTP sobrescrita pelo Odoo) fixo no
  topo da fase 2. Destino `Configuracao` ligado no `montar_shell`; `nvs_flash`
  acrescentado aos `REQUIRES` do `src/CMakeLists.txt`.
  **Verificado por toque sintético e captura:** PIN errado recusa e limpa; `0000`
  entra; o teclado nunca tapa o campo em edição (a área encolhe e rola); o QR sai
  preto sobre cartão branco, inteiro; `< Voltar` volta ao dashboard **e retranca**
  (a captura de re-entrada é byte-idêntica à primeira, crc `31b1c7ce`). Troca de
  PIN gravada e reconfirmada: com `1379` gravado, `0000` passa a ser recusado e o
  aviso de fábrica desaparece; restaurado a `0000` no fim. PNG em
  `docs/capturas/t8-*.png`.
  **Só o PIN persiste** — o resto é interface à espera da T11.

- 2026-07-28 — **UI Task 7** — tela de diagnóstico ([plano](docs/superpowers/plans/2026-07-28-ui-coletor-dashboard.md)).
  `ui_diag.c` novo (tela cheia opaca com `< Voltar`, `lv_table` do barramento e
  bloco de rede), `ui_voltar_ao_dashboard` finalmente escrito no `ui_gaveta.c`,
  destino `Diagnostico` ligado no `montar_shell` e o mock a alimentar três
  endereços e a rede. **Primeiro destino da gaveta que abre.**
  **Verificado por toque sintético e captura** (já com dedos deste lado):
  `TAP 8 240` abre a gaveta, `TAP 138 64` abre o diagnóstico, a tabela mostra os
  endereços 1 e 2 a responder (latências a variar entre 10 e 30 ms), o 3 a
  `sem resposta` com a linha inteira a vermelho e o CRC acumulado a amarelo, e o
  bloco de rede completo. Os três estados do MQTT capturados separadamente:
  `conectado` a verde, `sem rede` e `auth recusada - cadastro no Odoo` a vermelho
  mas com textos distintos (design §5.2). `TAP 72 23` volta ao dashboard, e duas
  capturas a 10 s de intervalo passados os 15 s de congelamento mostram 2/3 e
  depois 3/3 — o carrossel devolvido intacto. Entrar e voltar duas vezes seguidas
  também funciona. PNG em `docs/capturas/t7-*.png`.
  **Desvios ao plano:** (1) o plano passava `1` como último argumento de
  `ui_gaveta_registrar_destino` — esse campo é o `futuro` da Task 6, e pô-lo a 1
  teria apagado o item que acabou de ganhar tela; passa-se `0`; (2) o LVGL 9 não
  tem estilo por célula no `lv_table`, então a cor vem de um callback
  `LV_EVENT_DRAW_TASK_ADDED` que lê `base.id1/id2` (o plano não dizia como);
  (3) o amarelo do CRC ganha ao vermelho da linha muda, para separar "cabo solto"
  de "ruído no barramento"; (4) latência de quem não responde é `-`, não `0 ms`;
  (5) o plano só mostrava o caso feliz do MQTT no mock — o requisito de §5.2 fica
  por provar assim, então o mock cicla os três estados de 10 em 10 s.

- 2026-07-28 — **screen-dump Parte 2** — injecção de toque sintético
  ([plano](docs/superpowers/plans/2026-07-28-esp32-screen-dump.md), Parte 2).
  `components/esp32_screen_dump/touch_inject.{c,h}` (segundo `lv_indev_t` do tipo
  POINTER, fila FreeRTOS drenada a **uma amostra por chamada** do `read_cb`),
  `tools/tap.py`, e o dispatcher do `screen_dump.c` a encaminhar
  `TAP`/`LONG`/`DRAG`/`RESET`. Corrigido de caminho o `char linha[16]` que
  truncava em silêncio qualquer `DRAG` (20 caracteres).
  **Verificado por captura:** `DRAG` avança exactamente uma página em 4 de 5
  ensaios (no 5.º a página avançou e um alarme do mock levou-a a `3/3`); os 10
  arrastos de preparação puseram sempre o rodapé em `1/3`. `TAP 8 300` abre e
  fecha a gaveta. **Congelamento ao toque confirmado:** duas capturas a 10 s de
  intervalo depois de um arrasto dão `3/3` e `3/3`; o controlo sem toque, no
  mesmo intervalo, passa de `1/3` a `2/3` — a fecha a pendência "falta a
  confirmação do Afonso: o congelamento ao toque" das Tasks 4 e 5. PNG em
  `docs/capturas/ti-*.png`.
  **Ficou por exercitar:** o `LONG` — nada na UI reage a toque longo ainda (só
  se confirmou que entrega 660 ms de PRESSED, porque o `CLICKED` da soltura
  continua a abrir a gaveta). O `TAP` num tile também não prova nada: o
  `ao_tocar_tile` é um stub até à Task 9.
  **NÃO resolve o espelhamento do digitalizador.** Isto não toca no GT911, no
  I2C, na calibração nem no vidro: com o touch espelhado em X a injecção passa
  em tudo e o painel continua avariado. Continua a precisar de um dedo humano,
  uma vez.
  **Desvios ao plano:** (1) as coordenadas sugeridas (`DRAG 700 300 200 300`)
  estão erradas quando há alarmes — a coluna ocupa x≈640..800 e o arrasto
  começava **em cima dela**, não na grade; passou a `DRAG 600 300 100 300`, que
  fica dentro da grade nas duas larguras (784 e 624 px); (2) o `ui_marcar_toque`
  entra por callback na config (`ao_tocar`) em vez de o componente conhecer a
  UI; (3) o mock gera alarmes de segundo a segundo e cada alarme novo chama
  `ui_dashboard_ir_para_sensor`, que salta de página **ignorando** o
  congelamento — é ruído em qualquer teste de paginação e explica os resultados
  contraditórios dos primeiros ensaios.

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

- [ ] **Aviso do que grava caiu abaixo da dobra na tela de configuracao.** Com o
  campo `hub_id` e o botao "Gravar broker" (T10), a grelha passou a ter 9 campos e
  3 botoes, e a nota que diz quais campos persistem so aparece rolando
  (`docs/capturas/t10-config-broker.png`). E o mesmo modo de falha que o §5.2 do
  spec descreve para a esteira: um aviso que ninguem ve nao avisa. Decidir o que
  cede — encurtar a nota, po-la no topo junto ao aviso do FTP, ou paginar os campos.
