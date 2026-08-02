# A virada da meia-noite, num arranque só — 2026-08-02

## O que este arquivo é

O `.parcial` do dia 2026-08-02, baixado por FTP da `COL-ESP32-01` às 00:09,
**nove minutos depois de nascer**. Não é um dia selado — é o começo de um,
capturado no ato.

Ele existe para provar uma coisa só: **a virada do dia funcionou sem
andaime, sem reinício e sem ninguém tocar na placa.**

## Por que importa

A T15 pede laço principal, rollover e watchdog. O rollover já tinha sido visto
uma vez, na virada do dia 31 — mas naquele dia a placa reiniciou várias vezes,
e um rollover que acontece perto de reinícios não distingue "o laço virou o dia"
de "o arranque encontrou um dia novo".

Desta vez não há essa dúvida. A mesma instância do laço que arrancou às
**03:28:57 do dia 1** fechou o dia 1 e abriu o dia 2, com **73 546 segundos de
uptime contínuo** medidos pelo status retido do MQTT — 20 h 25 min sem um único
reinício, e nenhum `arranques.txt` novo.

## Os números

```
# data_referencia: 2026-08-02
# coletor_pubkey_fingerprint: C0:6C:D0:85:2E:C9:ED:BE:49:59:D0:8A:AC:4C:71:1D:...

2|2026-08-02T00:00:05-03:00|SNR-ESP32-02|Bancada RS-485|pressao_diferencial|5.021|Pa|modbus_rtu|ok
174|2026-08-02T00:07:55-03:00|SNR-ESP32-02|Bancada RS-485|pressao_diferencial|5.084|Pa|modbus_rtu|ok

corpo: 174 linhas   ok: 174   sensor_offline: 0
```

Primeira linha **cinco segundos** depois da meia-noite — um ciclo de coleta. As
174 são leituras reais do N4AIB16 no barramento RS-485, nenhuma `sensor_offline`.

## O que este arquivo NÃO prova, e é a parte mais importante

**A placa passou as 20 h antes desta virada sem gravar uma única linha.**

O `2026-08-01` tinha sido selado às 03:28 pelo firmware de teste da T17. A placa
reiniciou 34 s depois, `arquivo_abrir` devolveu `ARQUIVO_JA_SELADO` — o que está
correto —, o `coleta.c` carimbou `s_dia_recusado`, e a partir daí parou de olhar
para o cartão. Mediu, mostrou na tela e publicou no MQTT durante 20 h 40 min.
Guardou nada. São ~15 000 leituras que existiram e não estão em lugar nenhum,
porque a telemetria MQTT vai com QoS 0 e sem retenção.

Ou seja: **a virada funcionou, e o dia inteiro antes dela é o defeito.** É o que
o plano das partes encadeadas está a consertar
(`docs/superpowers/plans/2026-08-01-partes-encadeadas-do-dia.md`).

Um leitor que veja só o arquivo do dia 2 vê um coletor impecável. Era esse
exatamente o problema.

## O que ainda falta da T15

- O **watchdog**.
- Exercitar a virada **de propósito**, em vez de esperar por ela. Esta foi
  observada, não provocada.

## Como foi capturado

```
python -c "import ftplib; ..."   # RETR contra 192.168.0.197:21, hub/1234
```

Baixado no minuto seguinte, não no dia seguinte. Em 2026-08-01 perdemos um dia
selado de 1,5 MB por deixar para depois: estava no cartão, o cartão foi limpo, e
ninguém o tinha baixado.
