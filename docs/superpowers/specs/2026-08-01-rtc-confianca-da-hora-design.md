# RTC PCF85063 e a confiança da hora — desenho

**Data:** 2026-08-01
**Estado:** aprovado pelo Afonso, pronto para virar plano de implementação

## O problema

O coletor assina um arquivo diário de prova regulatória. Cada linha leva um
carimbo de tempo, e o cabeçalho canônico assinado leva a `data_referencia` e o
`timezone_offset`. **Sem hora não há arquivo** — hoje, sem rede, o coletor não
grava prova nenhuma.

E há um buraco no que existe: o `relogio_valido()` (`src/rede/relogio.c:54`)
**trava em "sincronizado" na primeira vez e nunca mais destrava**. Uma vez que
a hora passe do limiar de sanidade, o coletor a considera boa para sempre —
inclusive dois meses depois, com deriva acumulada, ou depois de alguém a
empurrar para trás.

A placa tem um PCF85063 com bateria, que segura a hora entre reinícios. Isso
resolve metade: o coletor passa a saber *que horas são*. Falta a outra metade,
que é **saber se pode confiar nessa hora, e o que fazer quando não pode**.

## Decisões tomadas, e por quem

Todas do Afonso, em 2026-08-01:

| Questão | Decisão |
|---|---|
| Contra o que nos defendemos | **Deriva honesta.** A hora não pode ser alterada pela tela do ESP32; só pelo Hub ou remotamente pelo Odoo. Não é modelo adversarial. |
| Hora não confiável: gravar ou parar? | **Continua gravando, e grita.** Mesmo princípio do `sensor_offline`: registrar o que se sabe, incluindo o que se sabe que está ruim. Um buraco no arquivo é irrecuperável. |
| Erro tolerado no carimbo | **±1 minuto.** |
| Quem pode sincronizar | **NTP (primária) e o Hub por MQTT (secundária).** |
| Hub oferecendo hora anterior à nossa | **Aceita para trás só até 60 s**; recuo maior é recusado e registrado. NTP ajusta livremente. |
| Forma dos módulos | **Driver separado do chip, política em C puro com testes de host.** |

## O que a exploração descobriu, e mudou o desenho

**O Hub Pi NÃO tem RTC.** Verificado por `ssh hub`: `RTC time: n/a`, sem
`/dev/rtc`, dependendo de NTP (`System clock synchronized: yes`). Um Raspberry
sem RTC que reinicia sem internet volta com a hora que o `fake-hwclock`
salvou — congelada no último desligamento.

Isso inverte a intuição: **com a rede caída, a nossa placa com bateria é o
melhor relógio dos dois.** É a razão de o Hub não poder simplesmente mandar na
nossa hora, e de a regra do recuo existir.

**O RTC divide o barramento I2C0 com o expansor CH422G**, que é quem comanda o
CS do cartão SD. Ler a hora e ler o cartão disputam o mesmo barramento. O
projeto irmão bateu nisto e resolveu com trava compartilhada
(`FITADIGITAL/src/board_i2c0_bus_lock.h`).

**Quem cria e possui o barramento I2C hoje é o `ui.c`** — o painel é dono de um
recurso que o relógio e o cartão também usam.

## Arquitetura

### `src/placa/i2c.{c,h}` — dono do barramento (novo)

Possui o `i2c_master_bus_handle_t` e a trava. O `ui.c` deixa de ser dono e vira
cliente, ao lado do CH422G, do GT911 e do RTC.

Não é refatoração gratuita: sem isto o `pcf85063.c` precisaria incluir `ui.h`,
uma dependência invertida que reaparece depois como bug de concorrência difícil
de enxergar.

### `src/tempo/pcf85063.{c,h}` — o chip, e nada mais (novo)

Endereço 0x51, registradores 0x04..0x0A em BCD (mesma referência que o
`esp32-Fitadigital/src/net_time.cpp` usa). Três operações: ler, escrever, e
dizer se o oscilador parou.

**O bit de oscilador parado é a peça central.** O PCF85063 sinaliza, ele
próprio, que perdeu a hora — bateria removida, primeira energização. É uma
declaração do hardware, muito melhor do que adivinhar pelo ano estar em 2000.
É a nossa fonte de verdade para `SEM_HORA`.

Zero política aqui. Toma a trava do I2C em cada operação.

### `src/tempo/relogio_regra.{c,h}` — a política, testável no host (novo)

C puro, sem plataforma, no mesmo padrão do `src/crypto/assinador_regra.c` que
já existe. Duas decisões:

1. **Estado de confiança**, dado o instante atual e a última sincronização.
2. **Ajuste aceito ou recusado**, dado o delta proposto e a origem.

É aqui que os erros se escondem, e é por isso que fica separado: teste vermelho
antes de verde, com mutação.

### `src/rede/relogio.c` — orquestração (existente, estendido)

Lê o RTC no arranque, recebe NTP e Hub, chama a regra, guarda o estado em NVS,
e mantém a API que a UI e o arquivo já usam. O `relogio_valido()` deixa de ser
um latch de mão única.

## Estados de confiança

| Estado | Quando | Grava arquivo? |
|---|---|---|
| `SEM_HORA` | **O oscilador parou** — o chip declara que perdeu a hora | **Não** |
| `CONFIAVEL` | Sincronizou dentro do prazo | Sim |
| `ENVELHECENDO` | Passou de metade do prazo | Sim |
| `SUSPEITA` | Passou do prazo | **Sim**, e grita |

`SEM_HORA` é o único caso em que não gravar é o certo: um arquivo assinado
carimbado em 2000 é pior do que arquivo nenhum. A tela continua mostrando
leituras — medir e mostrar não exige hora, assinar exige.

`ENVELHECENDO` existe para avisar enquanto ainda dá tempo de alguém agir. Custa
uma comparação e não muda nada no arquivo.

**O caso do RTC rodando sem registro de sincronização** — NVS apagado, placa
nova que já teve hora, troca de firmware que limpou o namespace — resolve-se
como `SUSPEITA`, **não** como `SEM_HORA`. O oscilador nunca parou, então a hora
provavelmente presta; o que falta é a procedência. Grava e grita, que é a mesma
regra do Hub que não informa quando sincronizou. `SEM_HORA` fica reservado ao
caso em que o próprio chip declara ter perdido a hora — é a única situação em
que não temos hora nenhuma para carimbar.

## O prazo, e de onde ele sai

**7 dias**, até haver medição.

A conta: ±1 minuto de erro tolerado, dividido pela deriva do pior caso
(±100 ppm = 8,6 s/dia) = 7 dias. No caso típico do datasheet (±20 ppm =
1,7 s/dia) seriam ~35 dias.

**Não sabemos ainda em que faixa esta placa está**, e por isso vale o
conservador. A medição está no `TODO.md`: deixar a placa rodando alguns dias
comparando RTC com NTP. Quando houver número medido, o prazo sobe. O PCF85063
tem registrador de offset — se a deriva for consistente, dá para calibrar em
vez de só encurtar o prazo.

Cuidado registrado: medição só na bancada a 25 °C é um limite **otimista**. A
câmara fria muda a temperatura do cristal.

## Fontes e regras de sincronização

**NTP (primária).** Ajusta livremente, em qualquer direção. Zera a idade.

**Hub por MQTT (secundária).** O payload leva a hora **e quando o próprio Hub
sincronizou**. O coletor **herda a idade**: Pi sincronizado há duas horas
significa coletor sincronizado há duas horas, não "agora". Sem isso, dois
aparelhos cegos se confirmam mutuamente e ambos parecem confiáveis — que é pior
do que nenhum dos dois sincronizar.

**Hub sem informar quando sincronizou:** não zera a idade. A hora é usada
apenas para sair de `SEM_HORA` — melhor uma hora plausível do que nenhuma — e
o coletor nasce já em `SUSPEITA`.

**Regra do salto:**

| Origem | Para frente | Para trás |
|---|---|---|
| NTP | livre | livre |
| Hub | livre (relógio parado é caso legítimo) | **só até 60 s** |

Recuo maior vindo do Hub é recusado e o coletor mantém a própria hora. Os 60 s
não são arbitrários: são a mesma tolerância de ±1 minuto já decidida —
correção fina de deriva passa, salto de dias não.

**Onde o evento é registrado:** log de série e um contador no status MQTT.
**Não vai para o arquivo assinado** — o arquivo não muda neste desenho, e um
Hub oferecendo hora atrasada é problema de operação, não de prova. Um contador
em vez de só uma linha de log porque isto acontece repetidamente enquanto o
Pi estiver com a hora errada, e o que interessa saber de fora é que está
acontecendo, não cada ocorrência.

**Estado em NVS:** última sincronização (epoch), origem, idade herdada.
Sobrevive ao reinício, como o RTC.

## O que "gritar" significa

- **Barra superior:** o relógio muda de aparência em `SUSPEITA`, de forma
  persistente.
- **Diagnóstico:** origem da hora, quando sincronizou, e o estado — o design
  §157 já pedia "fonte da hora" nessa tela.
- **MQTT:** dois campos novos no status retido (estado e idade). É por onde a
  SPA e o Odoo enxergam.
- **Buzzer: não.** Ele fica para excursão de sensor. Um bipe de relógio numa
  câmara fria vira o bipe que alguém desliga — e aí morre junto o que importa.
- **Bateria morta merece destaque no painel.** É uma falha de hardware barata
  que interrompe a prova (`SEM_HORA` não grava), e não pode ser uma linha
  discreta.

## O arquivo assinado NÃO muda

Nenhum campo novo no cabeçalho canônico. Isso decorre do modelo de ameaça
escolhido: se ninguém consegue mexer na hora pela tela, o carimbo é tão bom
quanto o RTC, e a ressalva operacional viaja por fora.

**A aresta, dita por extenso:** se um auditor pegar um arquivo e perguntar
*"como vocês sabem que o relógio estava certo naquele dia?"*, a resposta não
está dentro do arquivo — está no MQTT e no diagnóstico.

**Gatilho para revisar esta decisão:** no dia em que a hora puder ser alterada
por alguém (tela, comando local, técnico em campo), o modelo de ameaça deixa de
ser "deriva honesta" e o cabeçalho passa a precisar de origem e idade da
sincronização. Isso muda o contrato e obriga a mexer nos dois lados juntos —
firmware e `contrato/formato.py` do servidor.

## Testes

**No host, sobre `relogio_regra`:**
- fronteiras do prazo, logo abaixo e logo acima;
- idade herdada do Hub, incluindo o caso sem informação de idade;
- recuo por origem: NTP livre, Hub aceitando −60 s e recusando −61 s;
- oscilador parado virando `SEM_HORA`.

Cada teste tem de falhar quando a regra é invertida. Mutação, não fé — foi
assim que se descobriu, na T12, que um teste verde passava por cima de um
`stack-buffer-overflow`.

**No alvo:**
- ler e escrever o RTC;
- tirar a energia e provar que a bateria segura a hora;
- a medição de deriva do `TODO.md`.

## O que este desenho NÃO cobre

- **Calibrar o registrador de offset do PCF85063.** Depende da medição.
- **Comando de hora vindo do Odoo.** Chegaria pelo mesmo MQTT do Hub; muda
  quem origina, não o transporte.
- **A virada do dia e o watchdog**, que são da T15.
