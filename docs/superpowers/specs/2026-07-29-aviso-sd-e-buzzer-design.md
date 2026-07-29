# Aviso de cartao ausente e buzzer — desenho

**Data:** 2026-07-29
**Estado:** aprovado pelo Afonso, por implementar
**Escopo:** deteccao de presenca do cartao SD com aviso no ecra, e buzzer no DO0
accionado por alarme de sensor e por falha de sistema.

---

## 1. Problema

**O cartao ausente le-se hoje como cartao cheio.** `coleta.c` faz
`unsigned long sd_livre = 0; armazenamento_espaco_kb(&sd_livre, NULL);` e a
funcao nao mexe nas saidas em erro, portanto sem cartao a barra mostra `0 MB`.
Sao situacoes opostas: uma pede um cartao novo, a outra pede que alguem venha
buscar os ficheiros. Nao ha aviso nenhum a distingui-las.

Sem cartao, as leituras continuam a aparecer no vidro e a ser publicadas, **mas
nao ficam gravadas**. E a falha mais grave que este aparelho pode sofrer em
silencio: continua a mostrar numeros certos enquanto nao guarda nenhum.

O `2-DESIGN.md` ja pedia isto na tabela de falhas — *"SD falha ou enche: Alarme
na tela e por MQTT"*. Nao e feature nova, e uma linha do design por cumprir.

E nao ha ninguem para ouvir: o painel pode estar num corredor onde so se passa
de vez em quando. Dai o buzzer.

## 2. Decisoes

| # | Decisao | Porque |
|---|---------|--------|
| D1 | Deteccao **nos dois sentidos** — insercao e remocao a quente | Decisao do Afonso: ha troca de cartao em campo, e obrigar a reiniciar por ter esquecido o cartao e um passo que ninguem dara |
| D2 | Sonda de **5 em 5 s** (`SD_VERIFICA_MS`), a partir do ciclo de coleta que ja corre a 1 Hz | Quem acaba de meter o cartao fica a olhar: 30 s le-se como avariado. 1 s paga latencia de I2C sem necessidade. Em `#define` porque e o tipo de numero que o campo desmente |
| D3 | Aviso em **faixa no topo + barra de estado**, na `lv_layer_top()` | As telas cheias sao opacas de 800x480 e tapam a barra. Uma faixa na camada de conteudo ficava escondida exactamente quando o tecnico esta a investigar |
| D4 | A coleta **continua** sem cartao | O design manda: *"Continua publicando leitura por MQTT, marcada como sem lastro"*. Parar de medir por nao haver onde guardar perde duas coisas em vez de uma |
| D5 | Buzzer no **DO0 = OD0 do CH422G** (comando `0x23`, bit `0x01`) | E o que a placa tem. Saida digital isolada, sem PWM — **exige buzzer activo**, confirmado pelo Afonso |
| D6 | Padroes **distintos por ritmo**, nao so por duracao | Sensor: `200 on / 1800 off`. Sistema: `100/100 x3 + 2600 off`. Um trio nunca se confunde com um bipe unico, mesmo sem se contar |
| D7 | **Sistema ganha** quando as duas fontes tocam | Um sensor fora dos limites com o cartao fora significa que o desvio nao esta a ser gravado. Dois padroes sobrepostos nao se distinguem |
| D8 | Alarme de sistema **nao se cala**; alarme de sensor cala por politica **do sensor** | Decisao do Afonso. A politica vem do Odoo por sensor: B (rearma em 10 min) ou C (ate a condicao sair e voltar). **Default B** |
| D9 | Buzzer em **tarefa propria de 50 ms**, nao num temporizador do LVGL | Tem de tocar com a UI encravada — e nessa altura e quando mais importa. 50 ms e a resolucao que o trio de 100 ms exige |

## 3. Deteccao do cartao

Nao ha pino de deteccao: o [HARDWARE.md §6](../../HARDWARE.md) lista so
MOSI/SCK/MISO e o CS, que e o EXIO4 do CH422G. Sao duas perguntas com respostas
de custo diferente:

- **Saiu?** `sdmmc_get_status()` manda um CMD13 e devolve erro se ninguem
  responde. Nao monta nem le ficheiros.
- **Entrou?** So tentando montar. Nao ha alternativa sem pino.

API nova em `armazenamento/sd.h`, minima:

```c
/* Sonda o cartao e actualiza o estado interno. Chamar de 5 em 5 s, nao mais:
 * o CS vive no expansor I2C, portanto cada transaccao SPI do cartao carrega
 * latencia de I2C.
 * Devolve 1 se o estado MUDOU desde a ultima chamada — quem chama so mexe na
 * UI e no buzzer na transicao, nao a cada sonda. */
int armazenamento_reavaliar(void);
```

`armazenamento_montado()` ja existe e passa a ler o estado que esta sonda mantem.

O `coleta.c` chama `armazenamento_reavaliar()` a cada 5 ciclos. **Sem tarefa
nova e sem temporizador novo** — o ciclo de 1 Hz ja la esta.

**Quando a T8 existir, a remocao passa a ser detectada de graca**: a escrita
falha e diz-o no instante que interessa. A sonda fica so para a insercao. Hoje
nao ha escritas regulares, por isso sonda-se nos dois sentidos.

## 4. O aviso no ecra

```
+----------------------------------------------------------+
| ((o --   ^ OK   [!] SEM CARTAO                  14:32:07 |
+----------------------------------------------------------+
| /!\  SEM CARTAO SD - as leituras NAO estao a ser gravadas |
+----------------------------------------------------------+
```

- **Barra de estado:** `sem cartao` a vermelho, com o icone tambem vermelho, em
  vez de `0 MB`. Corrige a mentira actual.
- **Faixa:** 32 px, fundo `COR_ALARME_FUNDO`, texto `COR_ALARME`, na
  `lv_layer_top()`. Diz a **consequencia** (`as leituras NAO estao a ser
  gravadas`) e nao o facto — o facto ja esta na barra, e e a consequencia que
  faz alguem agir.
- Aparece e desaparece sozinha com o estado. **Sem botao para dispensar**: um
  aviso que se pode calar e um aviso que se cala.

## 5. O buzzer

### Decomposicao

```
src/aviso/padrao.h/.c   — maquina de estados dos padroes. SEM hardware, SEM
                          FreeRTOS. Entra: que fontes estao activas + o tempo em
                          ms. Sai: buzzer ligado ou desligado. Testado no host.
src/aviso/buzzer.h/.c   — tarefa de 50 ms + escrita no CH422G. Fina de proposito.
```

A maquina de estados e pura porque e onde vivem os erros que nao se ouvem: um
trio que vira bipe, um padrao que nao reinicia, a prioridade trocada. Isso
testa-se no host, nao com o ouvido.

### Padroes

| fonte | padrao | ciclo |
|---|---|---|
| Sensor em alarme | `200 ms on / 1800 ms off` | 2 s |
| Sistema (sem cartao) | `100 on / 100 off`, tres vezes, depois `2600 off` | 3 s |

O bipe do sensor e insistente mas suportavel durante horas: e uma condicao de
processo, alguem tem de ir ver, nao e emergencia.

### Prioridade

Com as duas fontes activas toca **so** o padrao de sistema (D7). Ao sair a
condicao de sistema, o padrao de sensor recomeca **do inicio do ciclo**, nao a
meio — um bipe cortado le-se como avaria do proprio buzzer.

**No arranque o buzzer esta desligado** e so toca depois de a primeira sonda do
cartao ter corrido. Um aparelho que apita durante o boot ensina o instalador a
ignorar o buzzer logo no primeiro minuto de vida.

## 6. Silenciar

Botao **`Silenciar`** no cabecalho da coluna de alarmes, que so aparece quando ha
alarmes — ou seja, exactamente quando e preciso. Nada de tocar em qualquer lado:
um silencio acidental e pior do que nenhum.

**Uma accao, semantica por sensor.** Um toque silencia todos os sensores que
estao a tocar, cada um segundo a sua politica:

| politica | comportamento | origem |
|---|---|---|
| **B** (default) | Cala 10 min. Ao fim disso volta a tocar se a condicao ainda durar | `politica_silencio` do sensor |
| **C** | Cala ate a condicao daquele sensor SAIR e voltar a entrar | idem |

**"Condicao nova" quer dizer uma borda de subida daquele sensor**, e nao um
sensor diferente entrar em alarme. Um sensor que sai do alarme e volta a entrar
volta a tocar nas duas politicas, mesmo que ainda estivesse dentro dos 10
minutos: a segunda violacao e informacao nova, e cala-la seria esconder o que o
tecnico pediu para saber. Um sensor DIFERENTE a entrar em alarme toca pelas suas
proprias contas, porque o silencio e por sensor e nao do buzzer.

**O silencio nao sobrevive a um reinicio.** E estado de sessao, guardado so em
RAM: quem reinicia o aparelho quer saber o que se passa agora, e um buzzer que
arranca calado por causa de um toque de ha uma semana e um buzzer avariado.

O campo `politica_silencio` vem da config retida do Odoo, que e a **T11, por
construir**. Hoje o campo existe, o caminho ate ao Odoo nao, e todo o sensor usa
B. Liga-se quando a T11 entrar, sem mexer nesta logica.

**Com o cartao fora o botao diz-se impotente em vez de fingir:** fica visivel mas
rotulado `Silenciar (sensores)`, e a faixa vermelha continua a explicar porque. Um
botao que parece calar e nao cala destroi a confianca em todos os outros botoes
do painel.

## 7. Verificacao

**No host** (`pio test -e native`, o modulo `padrao.c`): as duas maquinas de
estado ciclo a ciclo; a prioridade do sistema; o padrao de sensor a recomecar do
inicio quando o de sistema sai; o rearme dos 10 minutos na politica B; a
politica C a nao rearmar; e as duas fontes a sairem, que tem de deixar o buzzer
desligado e nao no ultimo estado.

**No alvo**, com o cartao a sair e a entrar a quente: sem cartao ao arrancar;
cartao inserido com a placa a correr (faixa some, buzzer cala); cartao removido
a quente (faixa volta, buzzer toca); e a faixa visivel **por cima** do ecra de
diagnostico, que e a razao de ela viver na `lv_layer_top()`.

**Os padroes medem-se por contagem de transicoes no log, nao a ouvido** — o
ouvido nao distingue 200 de 250 ms, e um padrao errado que soa plausivel e pior
do que um que nao soa.

## 8. Fora de escopo

- **Marcar a telemetria MQTT como "sem lastro"** quando nao ha cartao. E payload
  da T10 e merece a sua propria decisao.
- **Ligar o `politica_silencio` ao Odoo.** T11.
- **LED de estado.** O `2-DESIGN.md` junta "buzzer/LED"; so o buzzer foi pedido.
- **Rotacao do cartao acima dos 90%** (D10 do design). Outra coisa.

## 9. Documentacao a corrigir

O `2-DESIGN.md:212` e o `1-HANDOFF-LEIA-PRIMEIRO.md:165` poem **"buzzer/LED"
fora da v1**. Esta spec contradiz isso por decisao do Afonso. Os dois documentos
tem de dizer que o buzzer entrou, senao ficam a contradizer o codigo — e um
design em que nao se confia deixa de ser lido.
