# O dia em que a placa congelou às 18:45:29

## O que é este arquivo

O `.parcial` do dia 2026-08-02 da `COL-ESP32-01`, baixado por FTP às 20:25,
**depois** do congelamento e do reinício. 7 283 776 bytes, **26 250 linhas**,
`seq` contíguo de 1 a 26250, **status 100% `ok`**.

Ele é a prova de que a coleta não perdeu uma única linha — e é o instrumento com
que se mediu tudo o que se sabe sobre o incidente, porque cada linha carrega um
carimbo de tempo assinado.

## A medição que vale: a cadência do laço, meia hora a meia hora

```
hora     ciclos    medio  mediana      max
16:00       330     5.46     5.00     6.00
16:30       322     5.58     5.00    20.00   <---
17:00       311     5.80     5.00    21.00   <---
17:30       329     5.46     5.00     6.00
18:00       330     5.46     5.00     6.00
18:30       170     5.46     5.00     6.00   <--- congela no meio do balde
19:00       180     5.46     5.00     6.00
19:30       330     5.46     5.00     6.00
```

As **outras 33 meias-horas do dia** são todas, sem exceção, `5.46 / 5.00 / 6.00`.

## São DOIS eventos, e tratá-los como um faz o caso parecer insolúvel

### Evento A — 16:30 às 17:30, real, medido, e recuperou sozinho

As **únicas** anomalias de cadência do dia inteiro. Paradas de **20 e 21
segundos**, na janela exata em que o `RETR` de 6 MB começou a falhar (16:52), o
MQTT caiu (17:04) e o `LIST` levou 6,5 s (17:13).

O número bate com `CONFIG_FATFS_TIMEOUT_MS=10000` — um ou dois timeouts
consecutivos do mutex de volume do FatFs. É a contenção dos "dois donos do
cartão" que o `TODO.md` da T12.1 já descreve como *"10 s de paragem e uma linha
perdida por colisão, não deadlock eterno"*.

Aqui **não perdeu linha nenhuma**, só tempo. E recuperou.

### Evento B — 18:45:29, o congelamento

```
24671|2026-08-02T18:45:29-03:00|SNR-ESP32-01|ok
24672|2026-08-02T18:45:29-03:00|SNR-ESP32-02|ok
                    <- 1690 s de nada ->
        19:13:39  reinício físico do Afonso
```

**Nos 75 minutos antes dele o laço está perfeito**: média 5,46 s, máximo 6,00 s.
Zero degradação. Ele para entre um ciclo e o seguinte.

**A causa é desconhecida.** O que se sabe é o que ela **não** é:

| hipótese | como foi eliminada |
|---|---|
| continuação do Evento A | 75 min de cadência perfeita no meio |
| heap a esgotar | mínimo em 68483 B, imóvel em 11 batimentos e 14 falhas de MQTT |
| vazamento de descritores | o erro é `32774` = `0x8006` = `CONNECTION_TIMEOUT`, não `0x8002` = `CANNOT_CREATE_SOCKET`. O socket **foi criado**; o `connect` é que expirou — porque o broker estava fora. E às 16:57 o FTP ainda abria três `PASV` seguidos num orçamento de 10 sockets. |
| cartão inacessível | linhas saíram até o último segundo |

## Duas afirmações anteriores que este artefato DESMENTE

**1. "Há um buraco de `seq` 24671 → 24673."** Falso. A numeração é contígua de 1
a 26250. O 24671 e o 24672 são o par de sensores do **mesmo instante**
18:45:29. Nenhuma linha foi perdida, nem durante as paradas de 20 s.

**2. "Nem o bootloader ROM respondeu ao `esptool`, logo o chip estava morto."**
Contaminado, não usar. Em 2026-08-02 às 20:17 uma captura de **900 segundos deu
zero linhas** numa placa que ao mesmo tempo respondia `LIST` em 0,13 s e
entregava 7,28 MB por FTP. **A porta USB Serial/JTAG fica muda no lado do host
sem que a placa tenha nada.** O silêncio do `esptool` às 18:45 mediu a porta, não
o chip.

## Por que este incidente não tem medição de heap, e é evitável

O módulo `armazenamento/eventos.c` — o log técnico no cartão — entrou no
repositório em `b28fc32`, **2026-08-02 00:52:03**.

A placa arrancou em **2026-08-01 03:28:57**.

**O binário em execução é 22 horas mais velho que o módulo.** Por isso não existe
`eventos.log` no cartão, e por isso a única saída de heap era o serial — que
emudeceu. Um firmware com o log no cartão teria respondido em segundos o que
custou um dia inteiro de inferência.

E o `arranques.txt` continua a ser 56 linhas idênticas de `coletor arrancou`, sem
hora e sem motivo de reset. O `boot.log` do projeto irmão, no mesmo cartão,
mostra o que falta: `BOOT START | ms=684 | prev_reset=POWERON(1) | heap=230868/268156`.

## Por que ficou 28 minutos congelado em vez de reiniciar

```
sdkconfig.coletor:1217
# CONFIG_ESP_TASK_WDT_PANIC is not set
```

O Task Watchdog imprime e segue — **não reinicia**. Não é a causa do
congelamento; é a razão de ter sido preciso um humano olhar para a tela.

O `LEIA.md` da prova da T15 já listava, com todas as letras: *"O que ainda falta
da T15: o watchdog."*
