# Um dia selado deixou de calar o coletor — 2026-08-02

## O que se provou

Que a `COL-ESP32-02` (COM9), ao arrancar e encontrar o dia da data corrente
**já selado no cartão**, abre uma parte nova e continua a gravar — em vez de
ficar muda até a meia-noite.

É o cenário exato do incidente de 2026-08-01, em que a `COL-ESP32-01` mediu
20 h 40 min sem gravar uma linha e perdeu ~15 000 leituras.

## Como foi forçado

Sem tocar no cartão. O `COLETA_SELAGEM_FORCADA_S`, que já existia e provou a
T17, sela o dia de propósito:

```bash
PLATFORMIO_BUILD_FLAGS=-DCOLETA_SELAGEM_FORCADA_S=90 pio run -e coletor
esptool --chip esp32s3 --port COM9 --after hard-reset write-flash \
        0x20000 .pio/build/coletor/firmware.bin
```

Depois o firmware de produção por cima, e a placa arranca no estado que
interessa.

## As duas linhas que são a prova

Fase 1, o firmware de bancada selando e a coleta reabrindo:

```
I (154484) arquivo: selado /sdcard/2026-08-02_..._leituras.p13.txt com 3328 linha(s)
# parte: 14
# origem: reabertura_pos_selagem
I (156737) coleta: arquivo de 2026-08-02 aberto ... leituras retoma em seq=3329
```

A parte 13 sela com 3328 linhas; a 14 nasce declarando **por que existe**, e a
`seq` continua em **3329** — contínua ao longo do dia, atravessando arquivos.

Fase 2, o firmware de produção arrancando com o dia já selado:

```
I (7110) coleta: arquivo de 2026-08-02 aberto ... leituras retoma em seq=3329
```

**O que não aparece é tão importante quanto o que aparece:** não há
`"o dia ja esta selado; nada mais se grava nele"`, que era a única linha que o
firmware antigo emitia antes de emudecer por horas.

## O que este artefato NÃO é

- **Não é um arquivo selado validado pelo Hub.** A `COL-ESP32-02` não tem a
  credencial FTP gravada (grava-se pelo painel, ação física), portanto não deu
  para puxar o `.p14.txt` do cartão. A validação de um arquivo com partes
  contra o `ingestao/validador.py` fica para o plano 3, que é quem ensina o
  validador a ler `schema_version: 4`.
- **Não tem leituras reais.** O N4AIB16 está na COM3; nesta placa os canais
  saem `sensor_offline`. O que se prova aqui é o mecanismo das partes. O
  transdutor já foi provado na T17.
- **A `seq` fica em 3329 em todas as selagens da fase 1** porque o firmware de
  bancada sela em ciclo, sem tempo de gravar linha nova entre uma selagem e a
  seguinte. Isso é artefato do teste, não do mecanismo.

## Um efeito colateral que virou informação

O firmware de bancada sela **a cada volta** depois dos 90 s, não uma vez.
Em ~40 segundos queimou 15 partes. Foi acidental, mas mostra ao vivo o que o
`TODO.md` já registrava como dívida: **o teto de `ARQUIVO_PARTES_MAX` (99)
reintroduz o defeito**. Uma anomalia em ciclo gasta uma parte por vez e, ao
chegar às 99, o coletor volta a ficar mudo até a meia-noite.

O conserto previsto é o aviso de `"gravando": false` no status retido do MQTT,
que faz o caso deixar de ser silencioso — não um teto maior.

## Estado da bancada depois disto

A COM9 ficou com o **firmware de produção**, sem flag de bancada. O cartão dela
tem o dia `2026-08-02` partido em 15 partes seladas mais a que está aberta —
lixo de teste, não prova.

A COM3 não foi tocada em nenhum momento.
