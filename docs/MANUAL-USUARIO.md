# Manual do Usuário — Coletor Sentinela (ESP32-S3-Touch-LCD-4.3B)

Guia de uso do painel do coletor Sentinela para quem opera o equipamento em
campo: técnicos de manutenção, operadores de câmara fria/depósito e
instaladores. Não cobre programação nem configuração no Odoo — só o que
aparece no vidro de 800×480 do próprio coletor.

> Referência técnica (para quem mexe no firmware): [`docs/UI.md`](UI.md).
> Este manual descreve o comportamento visível ao usuário; não repete
> detalhes de implementação.

---

## Sumário

1. [Visão geral do painel](#1-visão-geral-do-painel)
2. [Tela principal — Dashboard](#2-tela-principal--dashboard)
3. [Menu (gaveta lateral)](#3-menu-gaveta-lateral)
4. [Coluna de Alarmes e esteira](#4-coluna-de-alarmes-e-esteira)
5. [Detalhe de um sensor](#5-detalhe-de-um-sensor)
6. [Histórico de alarmes](#6-histórico-de-alarmes)
7. [Diagnóstico](#7-diagnóstico)
8. [Configuração](#8-configuração)
9. [Avisos sonoros (buzzer)](#9-avisos-sonoros-buzzer)
10. [Situações comuns e o que elas significam](#10-situações-comuns-e-o-que-elas-significam)

---

## 1. Visão geral do painel

A tela é sensível ao toque. Não há botões físicos nem teclado — toda a
navegação é feita tocando na tela.

- **Tela padrão**: o **Dashboard**, com um cartão (tile) por sensor.
- Para abrir o **menu**, arraste a partir da borda esquerda da tela (ou toque
  no pequeno puxador cinzento que fica colado à borda).
- Para **voltar** de qualquer tela cheia (Diagnóstico, Configuração, Detalhe,
  Alarmes), toque no botão `‹ Voltar` no canto superior esquerdo.
- O painel **não tem sessão de usuário**: qualquer pessoa que segure o
  aparelho pode navegar pelas telas de leitura. Só a tela de **Configuração**
  é protegida por PIN (seção 8).

---

## 2. Tela principal — Dashboard

![Dashboard com quatro sensores, um em alarme](capturas/dashboard-1.png)

O Dashboard mostra um cartão por sensor cadastrado, organizado em grade.

### 2.1 Barra superior

| Item | Significado |
|---|---|
| 📶 `OK` / `--` | Estado do Wi-Fi. `OK` = conectado; `--` = sem rede |
| ⬆ `OK` / `--` | Estado da conexão MQTT (envio de telemetria). `OK` = publicando; `--` = sem cliente MQTT ativo |
| 🗂 `NNNN MB` | Espaço livre no cartão SD. Se aparecer **"sem cartao"** em vez de um número, o cartão não está montado — ver seção 10 |
| Hora (`HH:MM:SS`) | Relógio do coletor, sincronizado por NTP quando há rede |

### 2.2 Cartão de sensor (tile)

Cada cartão mostra:

- **Nome do sensor** (`sensor_id`, ex.: `CAM-01`) no canto superior esquerdo.
- **Valor atual**, em fonte grande, com uma casa decimal.
- **Faixa vigente** embaixo (ex.: `-20.0 ... -15.0 C`) — os limites mín./máx.
  configurados para aquele sensor. Se faltar um dos limites, aparece um
  travessão (`--`) no lugar dele; sem limite nenhum, o sensor nunca entra em
  alarme.
- **Estado**, no canto superior direito, só quando há algo a dizer:
  `ACIMA` / `ABAIXO` (violação de limite) em vermelho, ou o status cru do
  sensor (ex.: `sensor_offline`) em cinzento.

Cores do cartão:

| Aparência | Significado |
|---|---|
| Fundo escuro normal, texto branco | Sensor dentro da faixa |
| Fundo avermelhado, borda e texto vermelhos, `ACIMA`/`ABAIXO` no canto | Sensor **em alarme** |
| Valor e borda em cinzento, texto `sensor_offline` | Sensor **não está respondendo**; o painel mantém o **último valor lido**, não zera nem apaga |

### 2.3 Navegação entre páginas

Com mais sensores do que cabem numa tela, o Dashboard cria várias páginas.

- **Passo a passo — trocar de página manualmente:** arraste o dedo
  horizontalmente sobre a área dos cartões (arrasto para a esquerda avança,
  para a direita recua).
- **Automático:** as páginas trocam sozinhas a cada alguns segundos
  (carrossel). Um indicador `n/m` aparece no rodapé quando há mais de uma
  página.
- Se você tocar em algum lugar da tela, o carrossel **para por alguns
  segundos** para dar tempo de olhar ou tocar num tile, e depois volta a
  girar sozinho.
- **Passo a passo — abrir o detalhe de um sensor:** toque diretamente no
  cartão do sensor desejado. Isso abre a tela de [Detalhe](#5-detalhe-de-um-sensor).

### 2.4 Rodapé

Mostra o identificador do coletor (`coletor_id`, ex.: `COL-TEST-01`) à
esquerda e, quando houver mais de uma página, o indicador `página/total` à
direita.

---

## 3. Menu (gaveta lateral)

![Menu lateral aberto sobre o dashboard](capturas/pos-merge-gaveta.png)

**Passo a passo — abrir o menu:**
1. Toque e arraste a partir da borda esquerda da tela para dentro, **ou**
   toque no puxador cinzento vertical colado à borda.
2. O painel desliza e mostra a lista de opções.

**Itens do menu:**

| Item | O que faz |
|---|---|
| **Diagnostico** | Abre a tela de diagnóstico do barramento e da rede (seção 7) |
| **Configuracao** | Abre a tela protegida por PIN (seção 8) |
| **Alarmes** | Abre o histórico de alarmes (seção 6) |
| **Sobre** | Ainda não implementado (aparece esmaecido, "futuro") |

No rodapé do menu aparecem o `coletor_id`, a versão de firmware/config
(`fw x.y.z - cfg vN`) e o lembrete **"toque fora para fechar"**.

**Passo a passo — fechar o menu:** toque em qualquer ponto fora do painel
(sobre o Dashboard, que fica visível ao lado).

---

## 4. Coluna de Alarmes e esteira

![Dashboard com um alarme ativo e a coluna de alarmes à direita](capturas/t9-alarme-tile.png)

Enquanto houver **pelo menos um alarme ativo**, uma coluna vermelha aparece
na lateral direita de todas as telas do Dashboard (não aparece nas telas
cheias como Diagnóstico ou Configuração).

- O título da coluna mostra `ALARMES [n]`, onde `n` é a quantidade de
  alarmes ativos no momento.
- Cada alarme aparece como um cartão com: nome do sensor, valor atual, e a
  direção da violação com o tempo decorrido (ex.: `acima - 0 min`).
- Se houver mais cartões do que cabem na coluna, eles **rolam sozinhos**,
  de baixo para cima, continuamente (a "esteira") — não é preciso tocar.
- Tocar num cartão da coluna hoje **não abre nada** (o reconhecimento local
  de alarme ainda não está disponível).

Quando o último alarme sai, a coluna desaparece e os cartões do Dashboard
voltam a ocupar a largura toda da tela.

---

## 5. Detalhe de um sensor

![Detalhe de um sensor dentro da faixa, com gráfico das últimas leituras](capturas/t9-detalhe-tile1.png)

**Passo a passo — abrir:** no Dashboard, toque no cartão do sensor.

Itens da tela:

- **Nome do sensor** e, à direita, sua descrição/local (ex.: `Camara Fria 3`).
- **Valor atual** grande, com a unidade ao lado.
- **`atualizado há N s`** — há quanto tempo o coletor tentou ler o sensor
  pela última vez (não é a idade do dado quando o sensor está offline, veja
  a nota abaixo).
- **`Dispositivo: responde`** (verde) ou o status cru do sensor (vermelho),
  ex.: `sensor_offline`.
- **Gráfico "ULTIMAS 60 LEITURAS"**: uma linha por leitura recente. As linhas
  horizontais finas marcam os limites `max` e `min` vigentes (quando
  existirem). Se o sensor não tiver um dos limites, a linha e o rótulo
  correspondentes somem do gráfico.
- Quando o valor viola um limite, o número e o rótulo de estado ficam
  vermelhos e mostram por escrito **`ACIMA DO MAXIMO`** ou
  **`ABAIXO DO MINIMO`** (veja exemplo abaixo) — a curva também é desenhada
  passando por cima/por baixo da linha de limite correspondente.

![Detalhe de sensor em alarme, acima do máximo](capturas/t9-detalhe-alarme.png)

> **Nota:** com o sensor offline, `atualizado há N s` continua contando a
> partir da última **tentativa** de leitura, não do último valor bom — o
> número pode parecer "fresco" mesmo mostrando um valor antigo. Confie
> sempre no rótulo `Dispositivo:` para saber se o dado é atual.

**Passo a passo — voltar ao Dashboard:** toque em `‹ Voltar`, no canto
superior esquerdo.

---

## 6. Histórico de alarmes

![Histórico de alarmes com várias entradas](capturas/historico-cheio.png)

**Passo a passo — abrir:** Menu → **Alarmes**.

- O título mostra quantos episódios estão guardados (ex.: `50 de 61` — o
  painel guarda os 50 mais recentes desde o último reinício).
- Cada linha é um episódio de alarme, com:
  - **Sensor** afetado;
  - **Limite** violado (`MAX` ou `MIN`);
  - **Entrada** — data e hora em que o alarme começou;
  - **Saída** — hora em que voltou ao normal, ou em branco se ainda estiver
    em curso;
  - **Duração**;
  - **Reconhecido** — hora em que alguém confirmou o alarme (ou `--` se
    ninguém confirmou ainda).
- Se houver mais linhas do que cabem na tela, **arraste verticalmente** para
  rolar a lista.
- Sem nenhum alarme desde o último reinício, a tela mostra apenas a mensagem
  **"sem alarmes desde o arranque"**.

**Passo a passo — voltar:** toque em `‹ Voltar`.

---

## 7. Diagnóstico

![Tela de diagnóstico com barramento sem resposta](capturas/t10-diag-rede.png)

Ferramenta para instalação e investigação de problemas em campo. Mostra o
estado interno do coletor, não o valor dos sensores.

**Passo a passo — abrir:** Menu → **Diagnostico**.

### 7.1 Tabela do barramento RS-485

![Diagnóstico com vários endereços e erros de CRC acumulados](capturas/diag-crc-antes-de-zerar.png)

Uma linha por endereço Modbus configurado:

| Coluna | Significado |
|---|---|
| **Endereco** | Endereço do dispositivo no barramento RS-485 |
| **Estado** | `responde` (verde) ou `sem resposta` (vermelho) |
| **Erros CRC** | Contador de quadros corrompidos recebidos daquele endereço, desde o último "Zerar CRC" ou desde o boot |
| **Latencia** | Tempo de resposta do dispositivo, em milissegundos (`-` quando não responde) |

Com mais endereços do que cabem na tela, **arraste verticalmente** dentro da
tabela para ver o restante — uma sombra no rodapé da tabela indica que há
mais linhas abaixo.

**Passo a passo — zerar a contagem de erros de CRC:** toque no botão
**`Zerar CRC`**, no canto superior direito. O botão passa a mostrar o
horário em que foi zerado (ex.: `Zerado 14:32`). Isso serve para avaliar se
uma intervenção no barramento (troca de cabo, aterramento, etc.) resolveu o
problema, olhando só para os erros **depois** da intervenção — o contador
real nunca é apagado, só a linha de base usada para calcular a diferença.

> **Importante:** esse contador vive só na memória do coletor. Reiniciar o
> aparelho zera tudo, e o valor não é gravado em lugar nenhum — é uma medida
> de sessão, não uma prova para o arquivo de leituras.

### 7.2 Bloco de rede e sistema

| Linha | Significado |
|---|---|
| **WiFi** | Nome da rede conectada e força do sinal (dBm) |
| **MQTT** | Estado da conexão com o broker (`sem cliente MQTT`, `auth recusada - ...`, ou conectado) |
| **SD livre** | Espaço livre no cartão, ou `sem cartao` |
| **Ultimo selado** | Nome do último arquivo diário fechado e assinado |
| **config_version** | Versão da configuração aplicada, vinda do Odoo |
| **Fonte da hora** | `NTP` (rede) ou outra fonte, se a rede estiver indisponível |

**Passo a passo — voltar:** toque em `‹ Voltar`.

---

## 8. Configuração

Tela protegida por PIN. Usada para provisionar o coletor (Wi-Fi, PIN de
acesso) e para consultar a chave pública usada nas assinaturas do arquivo
diário.

### 8.1 Entrar na tela

![Tela de PIN, com PIN de fábrica ativo](capturas/t8-pin-fabrica.png)

**Passo a passo:**
1. Menu → **Configuracao**.
2. Digite o PIN de 4 dígitos no teclado numérico da tela.
3. Toque em um número errado por engano? Toque em **`Limpar`** e digite de
   novo.

O **PIN de fábrica é `0000`**. Enquanto ele não for trocado, a tela mostra o
aviso em amarelo: *"PIN DE FABRICA ACTIVO: qualquer pessoa com o manual
entra. Troque-o em Configuracao > PIN novo assim que possivel."*

### 8.2 Campos de configuração

![Tela de configuração com os campos de Wi-Fi, broker e PIN novo](capturas/t10-config-campos-wifi.png)

| Campo | O que grava hoje |
|---|---|
| **SSID do WiFi** / **Senha do WiFi** | Sim — grava em memória permanente (NVS) |
| **PIN novo (4 dígitos)** | Sim — troca o PIN de acesso a esta tela |
| **Broker MQTT (host/porta)** | Sim — grava em NVS (botão `Gravar broker`) |
| **coletor_id** / **hub_id** | Sim — gravam junto com o broker |
| **Utilizador FTP** / **Senha FTP** | Sim — gravam em NVS (botão `Gravar FTP`) |

Um aviso em amarelo/vermelho na própria tela explica sempre, em texto, quais
campos gravam e quais não — confira ali antes de assumir que algo foi salvo.

**Passo a passo — trocar o PIN:**
1. Digite o novo PIN de 4 dígitos no campo **"PIN novo"**.
2. Toque em **`Gravar PIN novo`**.
3. Da próxima vez que entrar em Configuração, use o PIN novo.

**Passo a passo — configurar o Wi-Fi:**
1. Toque no campo **"SSID do WiFi"** — um teclado aparece na tela.
2. Digite o nome da rede e toque fora do teclado (ou no ícone de confirmar)
   para fechá-lo.
3. Repita para **"Senha do WiFi"**.
4. Toque em **`Gravar WiFi`**.
5. **Reinicie o coletor** — o Wi-Fi novo só entra em uso no próximo boot,
   gravar sozinho não reconecta.

**Passo a passo — configurar o FTP** (é por aqui que o Hub entra no coletor
para buscar os arquivos diários assinados):
1. Preencha **"Utilizador FTP"** e **"Senha FTP"**.
2. Toque em **`Gravar FTP`**.
3. Os **dois** campos são obrigatórios: com um deles vazio a tela recusa e
   não grava nada, e diz-lhe isso em vermelho. Um servidor de ficheiros sem
   senha por cima do cartão da prova é pior do que não ter servidor — o
   coletor recusa-se a ligá-lo.
4. **Reinicie o coletor** — o servidor lê a credencial uma única vez, no
   arranque.

> A credencial FTP configurada nesta tela é **sobrescrita** pela configuração
> que vier do Odoo assim que ela chegar; serve para o primeiro boot e para
> recuperação em campo. Hoje o Odoo ainda não envia campos de FTP, por isso
> esta tela é a única origem que existe.

### 8.3 Chave pública do coletor

![QR code e fingerprint da chave pública](capturas/t8-chave-qr.png)

**Passo a passo — consultar:** dentro de Configuração, toque em
**`Chave publica`**, no canto superior direito.

- **QR code**: contém a chave pública em formato PEM, usada para cadastrar
  este coletor no Odoo (enrollment).
- **Fingerprint**: versão curta e legível da chave, para conferência manual
  sem precisar ler o QR.

> Enquanto o assinador do coletor não estiver ativo, esta tela mostra um QR
> e um fingerprint **de exemplo**, marcados em vermelho como tal — não use
> esse fingerprint para cadastrar nada.

**Passo a passo — voltar:** toque em `‹ Voltar` (duas vezes, para sair da
tela de chave e depois da Configuração).

---

## 9. Avisos sonoros (buzzer)

O coletor tem um alarme sonoro (buzzer) para chamar atenção sem precisar
olhar para a tela. Dois padrões diferentes, para não confundir um problema
no sensor com um problema no próprio coletor:

| Situação | Padrão do bipe |
|---|---|
| **Alarme de sensor** (limite violado) | Um bipe curto a cada ~2 s — insistente, mas suportável por horas |
| **Falha de sistema** (ex.: cartão SD ausente) | Três bipes curtos seguidos, pausa mais longa, repete — inconfundível mesmo sem contar |

Regras importantes:

- **O alarme de sistema nunca se cala sozinho** enquanto a falha persistir.
- **O alarme de sensor pode ser silenciado** por 10 minutos (comportamento
  padrão) — ao final desse tempo, volta a tocar se a condição continuar.
  Esse comportamento vem da configuração de cada sensor no Odoo.
- Se as duas situações acontecerem ao mesmo tempo, **só o padrão de sistema
  toca** até ele ser resolvido; o aviso de sensor retoma do início depois.
- O silenciamento **não sobrevive a um reinício** do coletor.

---

## 10. Situações comuns e o que elas significam

| O que você vê | O que significa | O que fazer |
|---|---|---|
| Cartão com borda e texto **cinzentos**, `sensor_offline` | O coletor não está conseguindo ler aquele sensor no barramento; o valor mostrado é o **último bom**, não o atual | Verificar cabeamento/alimentação do sensor; conferir endereço em Diagnóstico |
| Cartão **vermelho**, `ACIMA`/`ABAIXO` | Sensor fora da faixa configurada | Verificar a condição física (porta aberta, equipamento desligado, etc.) |
| Faixa do cartão mostra `-- ... -- C` ou só um dos limites | Sensor sem limite mínimo e/ou máximo cadastrado — **nunca entra em alarme** nesse(s) sentido(s) | Conferir cadastro do sensor no Odoo |
| Faixa vermelha piscando no **topo de qualquer tela**, "SEM CARTAO SD" | O cartão SD não está montado — nenhuma leitura está sendo gravada com prova (arquivo assinado) | Verificar se o cartão está bem encaixado; reinserir se necessário |
| Ícone do SD mostra **"sem cartao"** em vez de MB livres | Mesma causa acima | Mesma ação acima |
| Ícone de Wi-Fi mostra `--` | Sem conexão à rede | Verificar Diagnóstico → linha `WiFi` para o motivo (sinal fraco, senha errada) |
| Ícone de upload (MQTT) mostra `--` | Telemetria não está sendo publicada (mas a gravação local continua normalmente) | Verificar Diagnóstico → linha `MQTT` |
| Dashboard mostra **"Sem sensores na configuracao"** | Nenhum sensor foi cadastrado ainda para este coletor | Aguardar/realizar o cadastro no Odoo |
| Bipes triplos e insistentes que não param | Falha de sistema (ex.: cartão SD ausente) | Resolver a causa raiz — esse alarme não silencia |
| Bipe único a cada ~2 s | Alarme de sensor ativo | Ver seção 9 sobre silenciamento |

---

*Este manual reflete o comportamento do painel verificado em
2026-07-29. Itens marcados como "ainda não" no firmware (broker, coletor_id
e credencial FTP configuráveis pela tela; reconhecimento local de alarme;
tela "Sobre") ficam para versões futuras — consulte
[`TODO.md`](../TODO.md) para o estado atual do projeto.*
