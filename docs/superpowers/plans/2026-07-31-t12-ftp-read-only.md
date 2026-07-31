# T12 — Servidor FTP read-only (plano expandido)

Expande a Task 12 de `docs_sentinela/3-PLANO-IMPLEMENTACAO.md:1606`. O plano
original tem quatro passos e assume que basta escrever `ftpd.c`. Não basta: o
servidor é a **segunda tarefa a tocar no cartão**, e o cartão hoje só tem um
dono. As três costuras estão nas tasks 1 e 2 abaixo.

## Porquê

Sem FTP o Hub Pi não puxa nada: cada verificação obriga a tirar o cartão SD à
mão. O design (D2/D3) manda **pull** — o Pi busca, o coletor só expõe leitura,
para que um Pi comprometido não possa corromper a prova já assinada.

## Invariantes (do design, não negociáveis)

- **Read-only sempre.** `STOR`, `DELE`, `RNFR`, `RNTO`, `MKD`, `RMD`, `APPE` →
  `550 Permission denied`, mesmo autenticado.
- **Raiz travada em `/sdcard`** (`SD_PONTO_MONTAGEM`). Qualquer caminho que
  escape — `..`, absoluto para fora, `\` — responde `550`.
- **Passivo apenas.** `PORT` → `502`.
- **Uma sessão de cada vez.** Segunda ligação → `421 Too many connections`.
- **O laço de leitura não pode bloquear** por causa de um download.

## Estado do terreno

- SD montado em `/sdcard` por `src/armazenamento/sd.c`. O CS vive atrás do
  expansor I2C: `transaccao_com_cs()` (`sd.c:44`) escreve o CS por I2C à volta
  de **cada comando SD**.
- FatFs do IDF é `FF_FS_REENTRANT 1` (verificado em
  `framework-espidf/components/fatfs/src/ffconf.h:326`), portanto duas tarefas a
  ler o **volume** serializam-se sozinhas. O que **não** está serializado é o
  `armazenamento_reavaliar()`, que fala sdmmc por fora do FatFs.
- `armazenamento_ao_desmontar()` (`sd.h:57`) aceita **um** gancho, já ocupado
  pelo `coleta.c` (`largar_arquivos`). O comentário no header antecipa este dia.
- Credencial FTP: **não existe** em `config_agente.h`, e o
  `api/config_publisher.py` do Odoo não a envia. A tela
  (`src/ui/ui_config.c:514`) tem os campos e diz "NAO grava ainda (falta a T12)".

---

## Task 1 — Serializar o cartão e admitir um segundo dono de ficheiros

**Files:** `src/armazenamento/sd.c`, `src/armazenamento/sd.h`

Duas mudanças pequenas, ambas dentro do `sd.c`:

1. **Mutex recursivo do barramento.** Criado no `armazenamento_montar_sd()`
   (antes de qualquer transacção). Tomado dentro de `transaccao_com_cs()` e à
   volta do corpo **inteiro** de `armazenamento_reavaliar()` — recursivo
   precisamente porque o reavaliar aninha transacções lá dentro. Também no
   `armazenamento_espaco_kb()` e no `armazenamento_anexar_linha()`.
   Motivo, por escrito no código: o CS é uma escrita I2C separada da transacção
   SPI; duas tarefas a intercalar CS corrompem o comando da outra. Não é
   micro-optimização — é a diferença entre o download servir bytes e o arquivo
   perder uma linha.
2. **Lista de ganchos de desmontagem.** `armazenamento_ao_desmontar()` passa a
   guardar até 4 callbacks em vez de um; chamados por ordem de registo. É o que
   o comentário do header já mandava fazer "se algum dia houver dois donos".
   Nenhuma mudança em quem já chama.

**Verificação:** `pio run -e coletor` compila; `pio test -e native` continua
verde (o `sd.c` não entra no host, mas o `arquivo.c` usa o header).

**Commit:** `feat(sd): serialize the bus and admit a second file owner`

---

## Task 2 — Protocolo FTP puro, testado no host

**Files:** criar `src/rede/ftpd_proto.c`, `src/rede/ftpd_proto.h`,
`test/test_ftpd_proto/test_ftpd_proto.c`

Separado do `ftpd.c` por uma razão só: **isto é a fronteira de confiança** (uma
linha de texto vinda da rede vira um caminho no cartão) e só se testa no host se
não arrastar `lwip`. Sem sockets, sem FreeRTOS, sem `#include "lwip/*"`.

Superfície:

```c
typedef enum { FTP_ANON, FTP_USER_DADO, FTP_AUTENTICADO } ftp_estado_t;

typedef struct {
    ftp_estado_t estado;
    char cwd[FTP_CAMINHO_MAX];   /* sempre relativo à raiz, começa em "/" */
    char pendente[FTP_CAMINHO_MAX]; /* argumento de RETR/LIST/NLST/SIZE resolvido */
    ftp_accao_t accao;           /* NENHUMA, LISTAR, ENVIAR, TAMANHO, PASSIVO, FECHAR */
} ftp_sessao_t;

/* Consome UMA linha de comando (sem CRLF) e produz a resposta de controlo.
 * Devolve o número de bytes escritos em `resposta`, ou -1 se não coube. */
int ftp_processar(ftp_sessao_t *s, const char *linha,
                  const char *utilizador, const char *senha,
                  char *resposta, size_t max);

/* Resolve `arg` contra o cwd. 0 = caminho seguro (escreve em `saida` o caminho
 * ABSOLUTO no cartão, prefixado pela raiz); -1 = fuga, e quem chama responde 550. */
int ftp_resolver(const char *raiz, const char *cwd, const char *arg,
                 char *saida, size_t max);
```

Testes obrigatórios (TDD, vermelho antes de verde):

- `USER`/`PASS` certos → `230`; senha errada → `530`; qualquer comando antes de
  autenticar (incluindo `LIST`, `RETR`, `PWD`) → `530`.
- Cada um dos sete comandos de escrita → `550`, **autenticado**. O teste que
  falha se alguém acrescentar `STOR` um dia.
- `PORT` → `502`; `SYST` → `215 UNIX Type: L8`; `TYPE I` → `200`.
- `ftp_resolver` recusa: `..`, `a/../..`, `/..`, `..\\`, caminho absoluto
  `/etc/passwd`, e um `arg` que faça o resultado transbordar `max`.
- `ftp_resolver` aceita: `.`, `arquivo.txt`, `subdir/x.txt`, `/x.txt` (absoluto
  **dentro** da raiz), e normaliza `//`.
- `CWD` para fora da raiz → `550` e o `cwd` **não muda**.

**Verificação:** `pio test -e native -f "test_ftpd*"` verde. Correr também
`pio test -e native` inteiro (a suite tem 215 testes; não regredir).

**Commit:** `feat(ftpd): FTP command parser and jailed path resolution`

---

## Task 3 — Servidor: sockets, PASV, tarefa dedicada

**Files:** criar `src/rede/ftpd.c`, `src/rede/ftpd.h`; modificar
`src/app/main.c`

```c
int ftpd_iniciar(uint16_t porta, const char *usuario, const char *senha);
```

- Socket TCP `lwip` a escutar na `porta` (21), tarefa FreeRTOS própria,
  prioridade **abaixo** da coleta (a coleta é 3 — usar 2), pilha dimensionada
  com folga e a marca de água logada como o `coleta.c` já faz.
- **Sessão única:** `accept()` com sessão activa → escreve
  `421 Too many connections` e fecha imediatamente. Não enfileira.
- **PASV:** socket de dados novo por transferência, porta efémera do lwip,
  resposta `227 (h1,h2,h3,h4,p1,p2)` com o IP da própria interface (não
  hardcoded).
- **`LIST`** em formato UNIX (`-rw-r--r-- 1 ftp ftp <tam> <data> <nome>`) — é o
  que o `ftplib` do Python e o `hub/coletores_externos.py` vão parsear. `NLST` só
  nomes. Directórios com `d` no primeiro caracter. **O `.parcial` aparece na
  listagem** — é assim que o Pi distingue aberto de selado (D5).
- **`RETR`:** `fopen` próprio (nunca o descritor do `arquivo.c`), buffer de
  4 KB, e **entre blocos**: se `armazenamento_montado()` for falso, aborta com
  `426`. Um `vTaskDelay(1)` por bloco para não esfomear a coleta.
- **Gancho de desmontagem** registado (Task 1): fecha o `FILE*` da sessão e
  marca a transferência para abortar.
- Credenciais: lidas do NVS pelo `main.c` (namespace `"coletor"`, chaves
  `ftp_user` e `ftp_senha`, mesmo padrão do `wifi.c:66`), com omissão
  `hub` / vazio. Se a senha estiver vazia, **não arrancar o servidor** e dizê-lo
  no log — um FTP sem senha no cartão da prova é pior do que não haver FTP.
- Arranque no `main.c` **depois** do WiFi e do SD.

**Verificação:** `pio run -e coletor`; `nm` do ELF mostra `ftpd_iniciar`
(o `--gc-sections` já deitou fora módulos sem chamador neste projecto — ver
TODO §T7).

**Commit:** `feat(ftpd): read-only passive FTP server exposing the SD card`

---

## Task 4 — A tela grava a credencial

**Files:** `src/ui/ui_config.c`, `docs/MANUAL-USUARIO.md`

O botão "Gravar WiFi" já persiste SSID/senha em NVS. Estender ao par FTP
(`ftp_user`/`ftp_senha`) e corrigir o aviso `ui_config.c:599`, que diz
"Credencial FTP NAO grava ainda (falta a T12)". Manter o aviso do §5.3 do design:
a credencial daqui **é sobrescrita** pela config que vier do Odoo — quando o
`config_publisher.py` a passar a enviar, que hoje não envia.

Só passa a valer no reinício seguinte, como o WiFi, e o ecrã tem de o dizer.

**Commit:** `feat(ui): persist the FTP credential from the provisioning screen`

---

## Task 5 — Verificação na bancada (exige hardware do Afonso)

Do plano original, passos 2 e 3, mais o que as costuras acrescentam:

1. Cliente FTP real a partir do WSL2 (`ftplib`): `NLST`, `RETR` de um selado,
   e `STOR` **recusado**. O `RETR` baixado tem de passar no
   `ingestao/validador.py` do hub — bytes idênticos, senão o transporte não
   serve para nada.
2. Download de um ficheiro grande com a coleta a correr: `seq` contínuo no
   monitor série, sem buracos, e o ficheiro do dia continua a validar depois.
3. **Tirar o cartão a meio de um `RETR`**: o servidor tem de responder `426` e a
   placa não pode reiniciar. É o teste do gancho da Task 1.
4. Segunda ligação com sessão activa → `421`.

**Nota de bancada:** grava-se na `COL-ESP32-02` (COM9); a `COL-ESP32-01` (COM3)
tem o N4 ligado e ele partilha o GPIO43/44 com a UART0 do bootloader.
