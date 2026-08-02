# Toda medida tem destino — desenho

**Data:** 2026-08-01
**Estado:** aprovado pelo Afonso, pronto para virar plano de implementação

## O incidente que originou isto

Em 2026-08-01 a `COL-ESP32-01` passou **10 h 26 min medindo e não gravando
nada**. A placa estava perfeita por fora: `online` no MQTT, RSSI -52, heap
plana, valores reais do N4AIB16 na tela e publicados de 5 em 5 s. Cerca de
**15 000 leituras** existiram e não ficaram em lugar nenhum — a telemetria MQTT
vai com QoS 0 e sem retenção, e o Hub que deveria estar do outro lado ouvindo
não roda desde 30 de julho.

A causa, na ordem em que aconteceu:

1. O arquivo do dia `2026-08-01` foi selado às 03:28 pelo firmware de teste da
   T17 (104 linhas, todas `sensor_offline`).
2. A placa reiniciou 34 s depois, com o **mesmo dia** no relógio.
3. `arquivo_abrir` devolveu `ARQUIVO_JA_SELADO`
   (`src/armazenamento/arquivo.c:313-319`) — o que está **correto**, um dia
   selado não se reabre.
4. `coleta.c:381-385` carimbou `s_dia_recusado` e, a partir daí,
   `coleta.c:378` sai **antes** de sequer olhar para o cartão. Até a
   meia-noite, nada.

O sinal disso foi **um `ESP_LOGW` no serial, uma vez**. Nada no cartão, nada no
MQTT, nada na tela. Apagar o arquivo do cartão não teria adiantado: a recusa
vive na RAM, não no cartão.

Nenhum desses passos é um bug isolado. É uma lacuna de desenho: **a coleta pode
concluir que não tem onde gravar, e essa conclusão é aceitável para o código.**

## O invariante

> **Toda medida tem destino.** A coleta nunca decide *se* grava — decide
> *onde*. Só existem duas saídas: o arquivo do dia, ou a fila no cartão. Nunca
> lugar nenhum.

O propósito do coletor é coletar **e registrar**. Uma placa que mede e não
registra não é um coletor degradado; é outra coisa.

## Alcance

Cinco estados, hoje, terminam em medida perdida. Quatro entram neste desenho —
os que têm o cartão montado.

| # | Estado | Hoje | Depois |
|---|---|---|---|
| 1 | Dia já selado, mesmo dia | descarta até a meia-noite | **parte nova do dia**, encadeada |
| 2 | Falha de gravação larga o dia | descarta até reabrir | **parte nova do dia**, encadeada |
| 3 | Sem hora confiável | descarta | **fila**, depois recuperação |
| 4 | Sem identidade do cadastro | descarta | **fila**, depois recuperação |
| 5 | Cartão fora / desmontado | descarta | **fora do alcance** |

O estado 5 exigiria segurar as medidas em RAM ou NVS até o cartão voltar. A
SRAM interna é o recurso escasso desta placa e já nos custou um dia de
depuração; fica deliberadamente de fora.

## Decisões tomadas, e por quem

Todas do Afonso, em 2026-08-01:

| Questão | Decisão |
|---|---|
| Até onde a garantia alcança | **Os quatro estados com cartão montado.** Cartão fora fica de fora. |
| Peso da medida gravada fora do fluxo normal | **Gravada e marcada.** Assinada e encadeada como qualquer outra, com o cabeçalho declarando que nasceu fora do normal, e o Hub sinalizando para auditoria. |
| Sem hora ou sem identidade | **Segurar e despejar, num arquivo temporário no SD** — não em RAM. Quando hora e identidade se estabelecem, calcula os instantes e despeja no arquivo do dia como leituras normais. Mais um log técnico para análise. |
| Contador global de medidas em flash | **Cortado.** Avaliado e recusado (ver "O que foi descartado"). |
| Dia selado, mesmo dia | **Arquivo novo do mesmo dia**, encadeado ao `hash_final`, com o cabeçalho declarando a origem. Nunca muta o que já foi assinado. |
| Teto do arquivo temporário | **Sem teto até o cartão encher.** 30 GB dão ~10 anos ao ritmo de hoje. |

## A fila no cartão

`/sdcard/fila.dat`, append puro, **sem assinatura**. Não é prova — é fila. A
assinatura só faz sentido depois que a linha tem o instante definitivo, e por
isso é aplicada no despejo.

Para que ninguém injete leituras trocando o cartão, cada linha carrega o elo de
uma cadeia SHA-256 própria da fila. O despejo confere a cadeia antes de
promover; o que não encadeia vai para o log e **não** é assinado. O custo é o
mesmo hash que a linha normal já paga.

Cada arranque abre a fila com um marco:

```
#A|<contador_de_arranque>|<motivo_do_reset>
1|<uptime_ms>|SNR-ESP32-01|temperatura|71.961|ok|<hash>
2|<uptime_ms>|SNR-ESP32-02|pressao_diferencial|5.14|ok|<hash>
```

O marco existe porque o `uptime` zera a cada reinício. Sem ele, os instantes de
dois arranques diferentes se misturariam sem que ninguém percebesse.

O `contador_de_arranque` **não** é o contador global em flash que foi
descartado. É um ordinal local à própria fila: o número de marcos `#A` que já
existem em `fila.dat`, mais um. Serve só para separar segmentos dentro do
arquivo e não precisa sobreviver ao apagamento da fila. O `motivo_do_reset` vem
do `esp_reset_reason()`.

## A auto-recuperação

Dispara quando **hora e identidade** ficam as duas disponíveis. Para cada linha
da fila pertencente ao arranque corrente:

```
instante_real = instante_da_ancora - (uptime_da_ancora - uptime_da_linha)
```

As linhas viram leituras normais no arquivo do dia — assinadas, encadeadas, com
`seq` contínua. O cabeçalho da parte que as recebe declara
`# origem: recuperacao_fila`, e é isso que o Hub sinaliza para auditoria.

### O caso sem âncora

Um arranque que mediu e morreu **antes** de a hora chegar deixa linhas cujo
`uptime` nunca se converte em instante. Descartar contraria o invariante.

Decisão: promover assim mesmo, carimbadas com o instante da âncora seguinte, e
declarar o que elas são no cabeçalho assinado:

```
# origem: recuperacao_sem_ancora
# instante_incerto: 47 linhas, entre 2026-08-01T03:12:44-03:00 e 2026-08-01T03:29:01-03:00
```

O limite inferior é o último instante que o coletor conheceu — o carimbo da
última linha gravada antes do arranque cego. Quando ele não existe (primeiro
arranque de fábrica, cartão limpo), o campo sai como
`# instante_incerto: 47 linhas, antes de 2026-08-01T03:29:01-03:00`, sem limite
inferior. O Hub tem de aceitar as duas formas.

O valor sobrevive, a incerteza fica declarada no próprio artefato assinado, e o
Hub trata como dado de segunda classe. É o único ponto do desenho onde
entregamos um instante que não sabemos — e é preferível entregá-lo marcado a
jogar a medida fora.

## As partes do dia

A parte 1 mantém **exatamente** o nome de hoje. O sufixo só entra a partir da
segunda:

```
2026-08-01_HUB-0001A2F3-COL-ESP32-01_leituras.txt        <- parte 1, nome de sempre
2026-08-01_HUB-0001A2F3-COL-ESP32-01_leituras.p2.parcial <- parte 2
```

O dia normal — uma parte só — produz o arquivo idêntico ao de hoje. A mudança
só aparece quando algo deu errado, que é como deve ser.

Cabeçalho da parte nova, tudo dentro do `hdr_sig`:

```
# schema_version: 4
# parte: 2
# seq_inicial: 105
# continua_de_hash: 5d92aafb42cb93df936f1a20594e6a24851184215bc5b2fdf30fdc40cb8b4065
# origem: reabertura_pos_selagem
```

`origem` é um conjunto fechado de cinco valores:

| valor | quando |
|---|---|
| `normal` | parte 1 de um dia comum |
| `reabertura_pos_selagem` | estado 1 — o dia já estava selado |
| `falha_de_gravacao` | estado 2 — o dia foi largado por erro de escrita |
| `recuperacao_fila` | estados 3 e 4, com âncora |
| `recuperacao_sem_ancora` | estados 3 e 4, sem âncora |

`seq` continua de onde a parte anterior parou — o dia lê-se como um fluxo só, e
um `seq` que pula passa a ser buraco, não estilo. O `seq_inicial` é explícito no
cabeçalho para que nada precise ser inferido.

O `schema_version` sobe para **4**. Campo novo dentro de assinatura é contrato
novo; manter o 3 quebraria o validador de forma silenciosa, que é exatamente o
pecado que este desenho conserta.

O que **não** muda: nenhum arquivo já selado é tocado. A parte 1 que o Hub
baixou continua byte por byte igual para sempre.

## O log técnico

`/sdcard/eventos.log`, texto puro, não assinado, append. Uma linha por evento,
carimbada com a hora, ou com o `uptime` enquanto não houver hora:

```
2026-08-01T03:29:01-03:00 | dia selado; abrindo parte 2 (seq 105, continua_de 5d92aa)
2026-08-01T03:29:01-03:00 | fila: 47 linhas do arranque 54, sem ancora
2026-08-01T03:29:02-03:00 | fila: 47 promovidas, 0 fora da cadeia
```

Teto de 256 KB com uma geração (`eventos.log.1`). Sem teto ele vira o próximo
problema.

Ele **não** substitui a marca no cabeçalho. O dossiê continua sendo o arquivo
assinado; o log serve para análise técnica.

## O que o Hub tem que aprender

Três mudanças no `~/odoo_sentinela`:

- **`ingestao/validador.py`** — aceitar `schema_version` 3 e 4, validar os
  campos novos dentro do `hdr_sig`, e devolver `parte`, `origem` e
  `continua_de_hash` no resultado.
- **`ingestao/ingestor.py`** — juntar as partes do dia, conferir que o
  `hash_final` da parte N é o `continua_de_hash` da N+1, e **sinalizar para
  auditoria** toda parte com `origem != normal`.
- **Regra nova** — um dia com partes só está completo se todas encadearem. Uma
  parte faltando vira buraco detectável. Hoje um dia truncado passa sem ninguém
  notar.
- **Regra nova, e a mais fácil de errar** — da parte 2 em diante, o
  `total_linhas`/`total_eventos` do rodapé é o total do **DIA** até o fim
  daquela parte, **não** o daquela parte. É ele que vira o `seq_inicial` da
  parte seguinte, e é o que mantém o `seq` contínuo ao longo do dia.

  Consequências para o Hub, todas obrigatórias:

  - **Não somar os totais das partes** — dá contagem dupla. O total do dia é o
    da **última** parte.
  - As linhas de uma parte N são `total(N) - total(N-1)`.
  - **A conferência de "não falta linha no fim" muda de lugar.** Hoje ela é por
    arquivo: `len(corpo) == total_linhas`. Com partes isso passa a ser falso —
    uma parte 2 com duas linhas declara `total_linhas: 5` — e um validador que
    insista nessa igualdade **recusa toda parte 2+**. A checagem não
    desaparece; ela sobe para o ingestor, que a faz sobre o dia encadeado
    inteiro.

  O `docs/CRIPTOGRAFIA-FAQ.md` explica que o rodapé existe porque "cortar
  linhas do fim faz o arquivo truncado não bater mais com o rodapé". Isso
  continua verdade para o **dia**, e deixa de ser verdade para o **arquivo**.
  Quem for escrever o validador tem de ler esta regra antes de tocar no
  `parse_arquivo`.

## Como isto conversa com a spec do RTC

A spec `2026-08-01-rtc-confianca-da-hora-design.md` decidiu **"continua
gravando, e grita"** para hora não confiável. Os dois desenhos concordam, e a
fronteira entre eles é:

| estado do relógio | destino |
|---|---|
| `SEM_HORA` | **fila** — não há data, não há nome de arquivo |
| `SUSPEITA` | arquivo do dia, marcado, conforme a spec do RTC |
| `ENVELHECENDO` | arquivo do dia, marcado, conforme a spec do RTC |
| `CONFIAVEL` | arquivo do dia, normal |

A fila cobre **só** o `SEM_HORA`. Com o PCF85063 implementado, esse estado
passa a durar segundos no primeiro arranque de fábrica e praticamente
desaparece depois — mas continua existindo, e continua tendo destino.

## Testes

Sobre os 265 que já existem, no host:

- **fila** — append, cadeia, marco de arranque, e linha adulterada tem que ser
  **recusada**
- **reconstrução de instantes** — com âncora, sem âncora, atravessando arranque
- **dia selado → parte 2** — o incidente de hoje, virado teste de regressão
- **falha de gravação → parte nova**
- **validador do Hub** — aceita v4, e **recusa** parte cuja cadeia não fecha
- **mutação** — quebrar o `continua_de_hash` e confirmar que o teste fica
  vermelho. Teste que não consegue falhar não é teste.

## O que foi descartado, e por quê

**Contador global de medidas em flash.** A ideia era um número sequencial que
nunca retrocede, gravado na NVS, incrementado a cada medida — assim se saberia
sempre a ordem em que as medidas chegaram, inclusive através de arquivos e dias.

Avaliado com números:

| | medidas/dia | `uint32` dura | `uint64` dura |
|---|---|---|---|
| hoje: 2 canais, 5 s | 34 560 | 340 anos | — |
| pior caso: 16 canais, 1 s | 1 382 400 | 8,5 anos | 36 bilhões de anos |

O tamanho não era o problema — `uint64` resolveria por ~4% a mais de arquivo. O
problema era o **desgaste da flash**: gravar na NVS a cada medida são 34 560
gravações por dia, contra ~100 mil ciclos de vida do setor. A saída seria
reservar em blocos (grava `próximo = atual + 1000`, serve os 1000 da RAM), ao
custo de queimar até 1000 números por reinício.

Afonso decidiu não fazer. O `seq` contínuo entre partes do dia já cobre a
detecção de buracos dentro de um dia, que era o caso que nos mordeu.

**Reabrir o arquivo selado.** Chegou a ser escolhido e foi revertido na mesma
conversa: cortar o rodapé destruiria uma assinatura válida e criaria duas
versões do mesmo dia caso o Hub já tivesse baixado a primeira. Manter o rodapé
como marco intermediário resolveria isso, mas exigiria que o validador lesse
arquivos com rodapé no meio. A parte nova encadeada dá a mesma garantia sem
mutar nada.

## O que este desenho NÃO resolve

- **Cartão fora.** Continua sendo perda. Fora do alcance, por decisão.
- **As 15 000 leituras de hoje.** Nada aqui é retroativo.
- **O Hub não puxar os arquivos.** É a T18, e está registrado à parte no
  `TODO.md`. Enquanto ela não existir, o arquivo fica no cartão por mais bem
  gravado que esteja.
- **A placa não avisar que parou de gravar.** Com este desenho ela não para
  mais — mas a lacuna de observabilidade (o `gravando: false` no status
  retido, a faixa na tela) continua valendo e está no `TODO.md`.
