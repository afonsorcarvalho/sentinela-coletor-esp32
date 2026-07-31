# UI do coletor — como funciona, o que esta verificado, o que nao esta

Documento para quem chega a este codigo sem contexto. Nao repete o spec: o spec
diz o que se quis, isto diz **o que o painel faz hoje**, com numeros medidos e
capturas a provar.

- Desenho: [`docs/superpowers/specs/2026-07-28-ui-coletor-dashboard-design.md`](superpowers/specs/2026-07-28-ui-coletor-dashboard-design.md)
- Armadilhas do LVGL/ESP32 que ja custaram tempo: [`docs/ARMADILHAS-ESP32-LVGL.md`](ARMADILHAS-ESP32-LVGL.md)
- Estado por task e divida conhecida: [`TODO.md`](../TODO.md)

Ultima verificacao completa: **2026-07-28** (Task 11).

---

## 1. Mapa dos ficheiros

| Ficheiro | O que e |
|---|---|
| `src/ui/ui.c` | bring-up do painel RGB + GT911, mutex, shell (barra, rodape, puxador), API publica |
| `src/ui/ui.h` | **a unica coisa que o resto do firmware conhece** |
| `src/ui/ui_interno.h` | partilhado entre os `ui_*.c`; `ui_sensor_t`, tectos, prototipos |
| `src/ui/ui_calc.{c,h}` | geometria pura, sem LVGL — testavel em `env:native` |
| `src/ui/ui_dashboard.c` | grade de tiles, paginacao, carrossel |
| `src/ui/ui_alarmes.c` | coluna da direita e esteira |
| `src/ui/ui_gaveta.c` | gaveta esquerda e troca de tela cheia |
| `src/ui/ui_diag.c` | tela de diagnostico |
| `src/ui/ui_config.c` | tela de configuracao (PIN + campos) |
| `src/ui/ui_detalhe.c` | detalhe de um sensor (grafico das ultimas 60 leituras) |
| `src/ui/ui_mock.c` | gerador de leituras falsas; sai quando a T9 chegar |
| `src/ui/fonte_valor_96.c` | fonte gerada, so para a densidade 1 |

Tectos, em `ui_interno.h` / `ui_diag.c`:

```
UI_MAX_SENSORES  24      UI_HIST         60 amostras
UI_MAX_ALARMES   24      MAX_ENDERECOS    8   (em ui_diag.c, e local — nao ha UI_MAX_ENDERECOS)
```

---

## 2. As quatro densidades

`ui_definir_densidade(1|4|6|12)`. Qualquer outro valor cai em 4
(`ui_calc_densidade_valida`). **O default e 4**, escrito em `ui_dashboard.c`
(`int ui_densidade = 4;`).

Numeros **medidos** (larguras de tile calculadas por `ui_dashboard_reconstruir`,
com `gap = 8`; a distancia de leitura e o alvo de desenho do spec §3.1, nao uma
medicao):

| Densidade | Grade | Tile sem alarme (784 px) | Tile com alarme (624 px) | Fonte do valor | Distancia alvo |
|---|---|---|---|---|---|
| 1 | 1x1 | 768 x 384 | 608 x 384 | 96 px (`fonte_valor_96`) | 6+ m |
| **4** (default) | 2x2 | 380 x 188 | 300 x 188 | 48 px (embutida) | 3 m |
| 6 | 3x2 | 250 x 188 | 197 x 188 | 40 px (embutida) | 2 m |
| 12 | 4x3 | 186 x 122 | 146 x 122 | 28 px (embutida) | 1–1,5 m |

A fonte **nao muda** quando a coluna de alarmes entra e sai — so a largura do
tile. Fonte que se redimensiona sozinha faz o painel parecer instavel.

A de 96 px e gerada (`lv_font_conv`, Montserrat-Medium, so digitos/sinal/ponto) e
custa **17 892 bytes de flash**. As letras de unidade ficaram deliberadamente de
fora: o rotulo do valor so escreve `%.1f` e `--`; a unidade vive no rotulo da
faixa, a 16 px.

Trocar de densidade em runtime reconstroi a grade **sem reboot** — verificado
nesta task com 4 -> 6 -> 12 num arranque so.

---

## 3. Configuracao: chaves, defaults medidos, e o que ainda nao esta ligado

Defaults **lidos do codigo**, nao do spec:

| Chave do spec | Simbolo no codigo | Default medido | Onde |
|---|---|---|---|
| `ui.densidade` | `ui_densidade` | `4` | `ui_dashboard.c:17` |
| `ui.rotacao_s` | `ui_rotacao_s` | `8` | `ui_dashboard.c:19` |
| `ui.retoma_s` | `ui_retoma_s` | `15` | `ui_dashboard.c:20` |
| `ui.esteira_px_s` | `ui_esteira_px_s` | `32` | `ui_dashboard.c:21` |
| `ui.pin_config` | NVS `coletor`/`pin_ui` | `0000` | `ui_config.c` |

> **Nenhuma destas chaves e lida de lado nenhum.** Um `grep` por `ui.densidade`,
> `ui.rotacao_s`, `ui.retoma_s`, `ui.esteira_px_s` e `ui.pin_config` no `src/` nao
> devolve nada, e `ui_definir_densidade` / `ui_definir_ritmo` **nao tem chamador
> em codigo de producao** — so o mock, temporariamente, durante testes. Os
> defaults acima sao portanto os unicos valores que o painel ja teve em campo.
> Quem escrever o agente de configuracao (T11 do plano do firmware) e que os liga.

Os campos da tela de configuracao sao a excecao: **persistem todos em NVS**, no
namespace `coletor` — PIN (`pin_ui`, verificado na Task 8), WiFi (`wifi_ssid`,
`wifi_senha`), broker e identidade (`mqtt_host`, `mqtt_porta`, `coletor_id`,
`hub_id`) e credencial FTP (`ftp_user`, `ftp_senha`, as chaves que o
`main.c` le no arranque para o `ftpd_iniciar`). O PIN **aplica-se na hora** — o
`pin_gravar` actualiza o `pin_guardado` e o `pin_e_de_fabrica` no proprio
callback; todos os outros so se **aplicam** no reinicio seguinte, e a propria
tela diz isso por escrito. O que continua a perder-se sao as chaves `ui.*` da
tabela acima, que nao sao lidas de lado nenhum.

Outros valores fixos que ainda nao vem de lado nenhum: `coletor_id` no rodape e
na gaveta e `"COL-TEST-01"` literal; a versao de firmware/config na gaveta e
`"fw 0.1.0 - cfg v0"` literal; o PEM e o fingerprint da tela de configuracao sao
de exemplo e estao marcados como tal no ecra.

---

## 4. Os oito casos que ninguem tinha exercitado (2026-07-28)

Cada task anterior verificou o seu caminho feliz. Estes oito ficaram de fora e
foram exercitados aqui, alterando o `src/ui/ui_mock.c` **temporariamente** —
cinco gravacoes, e o mock revertido no fim (confirmado por `git diff`).

### 4.1 Sensor offline — **PASSA**

Mock: `CAM-01` passa a `status = "sensor_offline"` aos 25 s, **ja com historico**,
para se poder ver se o tile congela o ultimo valor ou poe travessao.

- **Tile** (`t11-offline-tile.png`): fundo normal, **borda cinzenta de 2 px**,
  valor `-18.9` em cinzento (`COR_OFFLINE`), `sensor_offline` escrito em cima a
  direita, faixa continua a mostrar `-20.0 ... -15.0 C`. **Mantem o ultimo valor**,
  como o spec §3.2 pede — nao ha travessao.
- **Detalhe** (`t11-offline-detalhe.png`): valor `-18.9` em cinzento,
  `Dispositivo: sensor_offline` a vermelho, curva parada no ponto em que a leitura
  deixou de entrar.

Uma ambiguidade que ficou a vista e que nao e bug: o detalhe continua a dizer
`atualizado ha 1 s` com o sensor offline. Esta certo do ponto de vista do codigo
(`atualizado_ms` marca a ultima *tentativa*, e ela foi ha 1 s), mas lido de pe a
frente do painel pode passar a ideia de que o numero e fresco. Registado no
`TODO.md`.

### 4.2 Sensor sem limites — **PASSA**

Mock: `CAM-02` com `tem_min = 0` **e** `tem_max = 0`; `AMB-01` so com maximo.

- **Tile** (`t11-offline-tile.png`, `t11-so-max-tile.png`): faixa escreve
  `-- ... -- C` e `-- ... 25.0 C`. Travessao no limite que falta, como a linha de
  alarme do contrato faz.
- **Detalhe** (`t11-sem-limites-detalhe.png`, `t11-so-max-detalhe.png`): as
  linhas de limite e os rotulos da goteira **desaparecem** as duas (sem limites)
  ou so a que falta (`min` escondido, `max 25.0` visivel). O grafico **nao parte**:
  reescala aos dados e a curva ocupa a altura toda com a margem de 1/8.
- Sem limites o sensor **nunca entra em alarme**, o que esta certo — nao ha
  criterio.

### 4.3 Zero sensores — **FALHOU, corrigido**

Nunca tinha sido visto. E estava mal: a mensagem saia **encostada ao canto
superior esquerdo** em vez de centrada.

Causa: `paginas[0]` tem `flex flow` (e o que arruma os tiles) e no LVGL 9 o
layout de flex **reposiciona os filhos por cima** do `align` que o
`lv_obj_center()` escreve. O `lv_obj_center` nao tinha efeito nenhum.

Correcao (uma linha, em `ui_dashboard.c`): centrar pelo proprio flex com
`lv_obj_set_flex_align(..., CENTER, CENTER, CENTER)` e largar o `lv_obj_center`.

Depois (`t11-zero-sensores.png`): `Sem sensores na configuracao / Aguardando
config do Odoo` centrada nos dois eixos, sem indicador de pagina no rodape.
**Carrossel parado confirmado por CRC**: duas capturas a 22 s de intervalo deram
o mesmo `crc ef73b176` — imagem byte a byte identica, nada se mexeu.

### 4.4 Diagnostico com mais de 3 enderecos — **PASSA EM PARTE**

Mock: 8 enderecos (o tecto de `MAX_ENDERECOS`) mais um nono, para ver se e
recusado.

- O nono **e recusado** em silencio, como o codigo promete. A tabela para nos 8.
- O **bloco de rede nao e cortado nem empurrado**: a tabela tem altura fixa de
  176 px e o bloco esta ancorado em y=234, portanto nao ha disputa de espaco.
- **Mas so cabem 4 linhas e meia.** Os enderecos 5 a 8 **so aparecem a rolar a
  tabela com o dedo** (`t11-diag-8-enderecos.png` mostra 1–4,
  `t11-diag-8-enderecos-rolado.png` mostra 4–8 depois de um arrasto). Existe uma
  barra de rolagem fina do lado direito e a 4.ª linha fica cortada a meio, e e so
  isso que anuncia que ha mais.

Num painel que ninguem toca isto e o mesmo modo de falha que o spec §5.2 descreve
para a esteira ("5 de 12 parecem 12 de 12"). Nao foi corrigido de proposito:
crescer a tabela obriga a encolher o bloco de rede, e nenhuma altura possivel
entre y=50 e y=468 mostra 9 linhas — e decisao de desenho, nao um descuido.
**Registado no `TODO.md`.**

### 4.5 Nome de ficheiro selado longo — **PASSA** (o aviso da Task 7 confirma-se, mas nao chega a partir)

A Task 7 avisou que um nome comprido podia quebrar linha e empurrar as linhas
seguintes. Confirma-se: **quebra mesmo**, e `config_version` e `Fonte da hora`
descem uma linha.

Provocado com dois tamanhos:

| Nome | Linhas | Resultado |
|---|---|---|
| 71 caracteres | 2 | cabe, com folga (`t11-diag-8-enderecos.png`) |
| 105 caracteres | 2 | cabe (`t11-selado-longo-antes.png`) |

O bloco tem 776 px de largura util e a font 20 dá ~75 caracteres por linha, com
altura de linha medida em ~28 px. Com 234 px de altura e 24 de pad sobram ~38 px
depois das 7 linhas — ou seja, **aguenta ainda uma terceira linha** (nome ate
~225 caracteres) e so parte na quarta.

Nao foi corrigido: `LV_LABEL_LONG_MODE_DOTS` truncava informacao que hoje se le
inteira, para resolver um caso que precisa de um nome tres vezes maior do que o
contrato produz.

### 4.6 Esteira de alarmes por tras de uma tela cheia — **PASSA**

Mock: 8 alarmes permanentes, com idades diferentes (1 a 8 min) para os cartoes se
distinguirem, e a esteira **abrandada para 8 px/s** por `ui_definir_ritmo`. Isso
e deliberado: a 32 px/s o ciclo com 8 cartoes sao 576 px = 18 s, e uma visita de
45 s ao diagnostico podia dar a volta e voltar ao mesmo sitio — "andou" e "nao
andou" ficavam indistinguiveis. A 8 px/s o ciclo passa a 72 s e a medicao decide.

- Antes (`t11-esteira-antes.png`): topo da janela em `CAM-04` (cortado ao meio),
  depois `CAM-03`, `CAM-02`, `CAM-01`, `AMB-02`. Gradientes visiveis nas duas
  bordas.
- Durante (`t11-esteira-diag.png`, `t11-esteira-diag-2.png`): diagnostico normal,
  a 45 s de intervalo. Nada travou; a captura responde na mesma.
- Depois (`t11-esteira-depois.png`): topo em `CAM-06`, ou seja **seis posicoes de
  cartao a frente** (~432 px). E as idades de todos os cartoes subiram exactamente
  1 min. Nao pode ser um ciclo completo disfarcado: o ciclo sao 576 px.

Conclusao: a esteira andou por tras da tela cheia, e o dashboard voltou intacto
(coluna com `[8]`, indicador `2/3`, tiles no sitio).

### 4.7 Densidades 6 e 12 recapturadas — **PASSA** (e um defeito cosmetico encontrado)

A Task 10 tinha assumido por inferencia que nao regrediram. Recapturadas nos dois
estados de largura:

| Captura | Estado |
|---|---|
| `t11-densidade6-a.png`, `t11-densidade6-c.png` | 6, grade 784 px, 2 paginas, carrossel a rodar (1/2 -> 2/2) |
| `t11-densidade6-estreita.png` | 6, grade 624 px com a coluna, tiles de 197 px |
| `t11-densidade12-b.png` | 12, grade 784 px, uma pagina so, **sem indicador de pagina** (spec §4) |
| `t11-densidade12-c.png` | 12, grade 624 px, dois tiles em alarme |

Nada regrediu: as fontes sao as certas (40 e 28), a faixa cabe, o `sensor_id` cabe.

**Defeito encontrado, nao corrigido:** na densidade **12 com a coluna de alarmes**
(tile de 146 px), o `sensor_id` e o texto de estado **encostam-se sem folga** —
le-se `CAM-03ABAIXO` numa unica palavra (`t11-densidade12-c.png`). Com `ACIMA`,
que e mais curto, ainda sobra espaco. E exactamente o risco que o spec §11 previu
("densidade 12 com sensor_id longo"), so que quem transborda e o par
id+estado, nao o id sozinho. Corrigir obriga a decidir o que cede — truncar o id,
abreviar o estado, ou empilhar — e isso e desenho. **Registado no `TODO.md`.**

### 4.8 Excursao abaixo do minimo no grafico de detalhe — **PASSA**

So se tinha visto acima do maximo. `CAM-03` (base -19.0, amplitude 1.2, minimo
-20.0) mergulha abaixo do minimo de forma periodica.

`t11-abaixo-do-minimo.png`: valor `-20.2` a vermelho, `ABAIXO DO MINIMO` por
escrito ao lado (nao so por cor), e a **curva passa por baixo da linha
`min -20.0`** em dois pontos do grafico. O eixo Y inclui a excursao com a margem
de 1/8, portanto o mergulho ve-se em vez de ficar colado a moldura.

---

## 5. O que continua por verificar, e porque

### 5.1 Precisa de um humano, sem alternativa

- **Espelhamento do digitalizador.** A injecao de toque cria um **segundo**
  `lv_indev_t` e nao passa pelo GT911, pelo I2C, pela calibracao nem pelo vidro.
  Com o touch espelhado em X toda a verificacao desta task passa e o painel
  continua avariado em campo. **Um dedo humano, uma vez, num canto conhecido.**
- **Legibilidade a distancia.** As colunas "distancia de leitura" da tabela do §2
  sao o alvo de desenho do spec. Ninguem pos os olhos a 6 m da densidade 1 nem a
  1,5 m da densidade 12. Uma captura de 800x480 vista num monitor nao responde a
  isto.
- **Contraste e brilho reais.** O tema escuro foi conferido contra o `ui_tema.h`
  quantizado a RGB565, nao contra o vidro num corredor com luz de teto.
- **Alvo de toque com luva.** O spec (U5) argumenta que o cartao inteiro de
  160x64 px e alvo possivel com luva. Nunca foi tentado com uma luva.

### 5.2 Nao existe ainda o que verificar

- **Modal do alarme, reconhecimento, tela "Sobre"** — fora de escopo por decisao
  (spec §8). Hoje o toque no cartao de alarme nao faz nada. O reconhecimento em
  particular arrasta a questao de quem assina, que o design poe no tier regulado.
- ~~**Historico**~~ — **existe** desde 2026-07-28: item `Alarmes` da gaveta, uma
  linha por episodio, 50 em RAM. Ver
  [o spec](superpowers/specs/2026-07-28-ui-historico-alarmes-design.md). A tela
  so MOSTRA o reconhecimento; quem o regista e quem chamar o
  `ui_historico_reconhecer`, que hoje nao tem chamador nenhum.
- **Toque longo (`LONG`)** — a injecao entrega 660 ms de PRESSED, mas nada na UI
  reage a toque longo.
- **Config vinda do Odoo** — ver §3: as chaves nao sao lidas por ninguem.
- **Endereco Modbus no detalhe** — o `ui_sensor_t` ainda nao o tem; chega com a T9.

### 5.3 Medicoes que faltam

- **FPS com a esteira a andar e 12 alarmes.** O spec §11 pede "medir FPS com 12
  alarmes antes de fechar o default" de `esteira_px_s`. A tarefa de metricas do
  `ui.c` ja imprime `vsync/s` e `flush/s` no log, mas ninguem correu a medicao com
  a coluna cheia. Nesta task viu-se `flush=16/s` e `0,73 ecras/s` com o dashboard
  normal, o que nao responde a pergunta.
- **Densidade 1 com a coluna de alarmes.** As capturas da Task 10 cobrem os 624 px,
  mas nao ha nenhuma da densidade 1 com a coluna presente **depois** desta task.

---

## 6. Ferramentas: captura e toque

Precisam de `pyserial`, `numpy` e `pillow`. O firmware tem de ter o componente
`esp32_screen_dump` ligado (ja tem).

### Captura

```powershell
python tools/snap.py COM9 docs/capturas/nome.png
```

Grava 800x480 e confere o CRC32. ~1,1–1,5 s por captura. Se disser
`sem resposta`, o firmware nao esta a servir o `SNAP`.

**O CRC serve de teste.** Duas capturas com o mesmo CRC provam que nada se mexeu
no intervalo — foi assim que se provou que o carrossel para com zero sensores
(§4.3) e que a gaveta retranca (Task 8).

### Toque

```powershell
python tools/tap.py COM9 "TAP 8 240"                  # toque
python tools/tap.py COM9 "LONG 400 240"               # 660 ms de pressao
python tools/tap.py COM9 "DRAG 600 300 100 300"       # arrasto (avanca uma pagina)
python tools/tap.py COM9 "DRAG 100 300 600 300"       # arrasto de volta (recua uma pagina)
python tools/tap.py COM9 "DRAG 400 200 400 60 700"    # arrasto vertical, 700 ms
python tools/tap.py COM9 "RESET"                      # limpa a fila e o estado
```

### Coordenadas que funcionam

| Alvo | Comando |
|---|---|
| puxador da gaveta | `TAP 8 240` |
| menu > Diagnostico | `TAP 138 64` |
| menu > Configuracao | `TAP 138 116` |
| `< Voltar` de qualquer tela cheia | `TAP 72 23` |
| tile 1 (linha 1, coluna 1), densidade 4 | `TAP 174 145` |
| tile 2 (linha 1, coluna 2), densidade 4 | `TAP 520 145` |
| tile 3 (linha 2, coluna 1), densidade 4 | `TAP 174 342` |

Os `x` dos tiles estao escolhidos para caírem no tile certo **nas duas larguras
de grade** (784 e 624 px). Com o `x` "natural" do centro do tile na grade larga
(210, 602) um alarme que entre entretanto reflui a grade e o toque abre o vizinho —
foi o que aconteceu na Task 9.

### A armadilha que custou mais tempo nesta task

**Encadeie os comandos numa unica invocacao do PowerShell.** Cada chamada nova
custa segundos de arranque do PowerShell e do Python, e o congelamento ao toque
so dura `ui_retoma_s` (15 s): entre duas invocacoes separadas o carrossel volta a
andar e o `TAP` seguinte abre o sensor da pagina errada. Aconteceu, e a primeira
captura de `t11-offline-detalhe.png` saiu com o `CAM-05` em vez do `CAM-01`.

Receita que funciona — navegar e tocar tudo de seguida, e so depois capturar:

```powershell
Set-Location "c:\...\ESP32-S3-TOUCH-LCD-4.3B"
python tools/tap.py COM9 "TAP 72 23"                  # sair de qualquer tela cheia
python tools/tap.py COM9 "DRAG 100 300 600 300"       # x3: recua ate a pagina 1
python tools/tap.py COM9 "DRAG 100 300 600 300"       #     (o arrasto satura na 1)
python tools/tap.py COM9 "DRAG 100 300 600 300"
python tools/tap.py COM9 "TAP 174 145"                # abre o detalhe do tile 1
python tools/snap.py COM9 docs/capturas/x.png
```

Cada `tap.py` refresca o congelamento, portanto a cadeia inteira corre com o
carrossel parado.

### Exercitar casos que o mock nao produz

Nao ha comando de serie para forcar estados. Altera-se o `src/ui/ui_mock.c`,
grava-se, verifica-se, e **reverte-se antes do commit** (`git checkout
src/ui/ui_mock.c`, depois `git diff` para confirmar). Foi assim que os oito casos
do §4 foram exercitados, em cinco gravacoes.

### Build

**Sempre pelo PowerShell, nunca pelo Git Bash** — o MSYS quebra o `idf_tools.py`
em silencio (ver `docs/BUILD.md`).

```powershell
Set-Location "c:\...\ESP32-S3-TOUCH-LCD-4.3B"
& "$env:USERPROFILE\.platformio\penv\Scripts\pio.exe" run -e coletor -t upload
```

Build limpo + upload: ~1m45s. So o `ui_mock.c` alterado: o mesmo, porque o link
domina.
