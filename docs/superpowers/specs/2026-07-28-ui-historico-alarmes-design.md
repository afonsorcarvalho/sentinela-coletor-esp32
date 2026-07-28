# Historico de alarmes — desenho

**Data:** 2026-07-28
**Estado:** aprovado pelo Afonso, por implementar
**Escopo:** interface grafica apenas. Dados mockados. Sem leitura do SD.

---

## 1. Problema

A UI so conhece alarmes vivos. `ui_alarmes.c` mantem a esteira do presente
(`ui_alarme_mostrar` / `ui_alarme_esconder`) e nao guarda memoria nenhuma: quando
o alarme sai, o cartao desaparece e nao fica rasto.

O tecnico em pe a frente do painel pergunta outra coisa — *este sensor ja
disparou antes? quantas vezes? quanto tempo esteve fora? alguem deu por isso?*
Nenhuma tela responde.

O arquivo diario de alarmes no SD (design §3) e a fonte de verdade a prazo, mas
depende da T8, que nao existe. Este desenho entrega a tela agora, sobre um anel
em RAM, com a leitura do SD a entrar depois sem mexer no layout.

## 2. Decisoes

| # | Decisao | Porque |
|---|---------|--------|
| D1 | Anel em RAM de **50 episodios**, com a leitura do SD a entrar quando a T8 existir | Entrega a tela sem esperar pela T8. O layout ja nasce preparado para a fonte maior |
| D2 | A tela **so mostra** o reconhecimento, nao reconhece | O design poe "ack com assinatura eletronica humana" no tier regulado (§ exclusoes). Reconhecer no painel arrasta quem assina, e isso e outra conversa |
| D3 | Uma linha por **episodio**, nao por transicao | O arquivo do SD guarda uma linha por transicao (`tipo_evento`). A tela emparelha-as. Modelos diferentes de proposito: o arquivo e para a auditoria, a tela e para a pergunta em pe |
| D4 | Alimentado de **dentro** do `ui_alarme_mostrar` / `ui_alarme_esconder` | Esses dois pontos ja fazem deteccao de borda. Enganchar ai garante que a esteira e o historico nunca discordam, porque leem o mesmo sinal no mesmo instante |
| D5 | Coluna do limite diz **`MAX` / `MIN`**, nao `ACIMA` / `ABAIXO` | Poupa 30 px de largura, que vao para a coluna do Sensor e fazem `CAM-EXPEDICAO-06` caber inteiro. A tabela tem cabecalho a dar o contexto; o tile nao tem, por isso o tile fica com `ACIMA`/`ABAIXO`. **Divergencia deliberada** |
| D6 | Rodape conta `50 de 137` desde o primeiro dia | Um anel enche e cala-se. A contagem e a diferenca entre uma tela honesta e uma que mente por omissao — o mesmo defeito corrigido no diagnostico e nos tiles em 2026-07-28 |
| D7 | O item `Historico` da gaveta passa a `Alarmes` e acende | O `Historico` estava registado como `futuro` a espera disto. O Afonso confirmou que sao a mesma coisa |

## 3. Arquitectura

Ficheiro novo `src/ui/ui_historico.c`, no molde do `ui_diag.c`: tela cheia opaca,
escondida por omissao, aberta pela gaveta, saida so pelo `< Voltar`.

### Alimentacao

Nao leva API nova para entrada e saida. `ui_alarmes.c:239` ja faz a deteccao de
borda — `ui_alarme_mostrar` so cria o cartao quando ainda nao existe um para
aquele sensor, e `ui_alarme_esconder` so remove quando encontra. Esses dois
pontos **sao** o inicio e o fim do episodio.

```
detector (T4, futuro)  ->  ui_alarme_mostrar  ->  esteira  (cartao)
        ou o mock                             \->  historico (abre episodio)

                           ui_alarme_esconder ->  esteira  (remove)
                                              \->  historico (fecha episodio)
```

Cuidado de implementacao: as duas funcoes sao chamadas **a cada segundo**, nao so
na transicao (ver `ui_mock.c`). Abrir e fechar tem de continuar a ser por borda:
so abre se nao houver episodio aberto para aquele sensor, so fecha se houver.

Uma funcao publica nova:

```c
void ui_historico_reconhecer(const char *sensor_id);
```

Carimba com a hora corrente o episodio **aberto** daquele sensor; se nao houver
nenhum aberto, o mais recente ja fechado. Se o sensor nao tiver episodio nenhum,
nao faz nada. Por agora so o mock a chama.

### Ligacao a gaveta

`ui.c:448` regista hoje `ui_gaveta_registrar_destino("Historico", "futuro", NULL, 1)`.
Passa a `ui_gaveta_registrar_destino("Alarmes", "", ui_historico_criar(tela), 0)`,
na mesma posicao da lista. O item deixa de estar apagado e passa a abrir a tela.

### Relogio

O historico precisa de hora de parede (`14:03`) e a UI nao tem nenhuma:
`ui_atualizar_status` recebe a hora ja formatada e so a pinta na barra. Nao ha
data em lado nenhum.

**Mudanca de assinatura**, um call site (o mock):

```c
/* antes */ void ui_atualizar_status(int wifi_ok, int mqtt_ok, unsigned long sd_livre_kb, const char *hora);
/* depois */ void ui_atualizar_status(int wifi_ok, int mqtt_ok, unsigned long sd_livre_kb, const char *dia, const char *hora);
```

A barra continua a mostrar so a hora. O historico guarda as duas e carimba os
episodios com a ultima recebida. Quando a T15/NTP existir, passa a alimentar
isto e mais nada muda.

## 4. Modelo de dados

```c
typedef struct {
    char sensor_id[48];
    char limite[4];           /* "MAX" / "MIN" */
    char dia_entrada[6];      /* "28/07" */
    char hora_entrada[9];     /* "14:03:07", mostra-se HH:MM */
    char hora_saida[9];       /* "" enquanto em curso */
    char hora_reconhecido[9]; /* "" se ninguem reconheceu */
    uint32_t entrada_ms, saida_ms;   /* so para calcular a duracao */
} episodio_t;

static episodio_t episodios[50];      /* anel, ~90 B cada, ~4,5 KB */
static size_t n_episodios, proximo;
static unsigned long total_episodios; /* conta TODOS, nao so os guardados */
```

`total_episodios` nunca decresce e e o que alimenta o `50 de 137` do rodape.

A duracao e **derivada**, nunca guardada: `saida_ms - entrada_ms`, ou
`agora - entrada_ms` enquanto em curso.

## 5. A tela

```
< Voltar   ALARMES                                          50 de 137
+-------------------------------------------------------------------+
| Sensor           Limite  Entrada       Saida     Duracao  Reconh.  |
| AMB-02           MAX     28/07 08:55   em curso  12 min   --       |
| CAM-01           MAX     28/07 14:03   14:21     18 min   14:25    |
| CAM-03           MIN     28/07 09:12   09:40     28 min   --       |
| CAM-EXPEDICAO-06 MIN     27/07 22:10   22:34     24 min   22:41    |
+-------------------------------------------------------------------+
```

| Coluna | px | Notas |
|--------|----|-------|
| Sensor | 205 | Trunca com reticencias (mesma maquina do fix dos tiles). A 205 px o id mais longo do mock cabe inteiro |
| Limite | 75 | `MAX` / `MIN` |
| Entrada | 130 | **Sempre** `DD/MM HH:MM`. Sem separadores de dia — o `lv_table` nao faz linhas que atravessem colunas, e a data em cada linha tira a ambiguidade entre ontem e hoje |
| Saida | 105 | `HH:MM`, ou `em curso` |
| Duracao | 105 | `18 min`. Para episodios que atravessem a meia-noite, e a duracao que desfaz a duvida, ja que a Saida so leva a hora |
| Reconhecido | 130 | `HH:MM` ou `--`. A largura e mandada pelo **cabecalho** (11 caracteres), nao pelo conteudo (5) |

Total 750 de 776 px.

- **Mais recente em cima**, como a esteira ja faz.
- Tabela de `y=50` a `y=458`, ~11 linhas visiveis — nao divide a tela com nada.
- **Sombra a desvanecer no rodape** da tabela e contagem no titulo: mesmo par do
  `ui_diag.c`, mesma razao. A sombra apaga-se ao fim da lista via
  `lv_obj_get_scroll_bottom`.
- **Estado vazio:** `sem alarmes desde o arranque`. A frase diz *desde o
  arranque* de proposito — e a verdade enquanto a T8 nao existir, e separa
  "nunca houve" de "nao me lembro".

## 6. Mock

Semeia **60 episodios** no arranque, espalhados por dois dias, com os tres
estados representados: reconhecido, por reconhecer, e em curso. Inclui pelo menos
um com o `sensor_id` longo.

60 e nao 12 de proposito: com 50 de capacidade, so assim o transbordo e a
contagem `50 de 60` ficam exercitados desde o primeiro segundo. Em 2026-07-28
apareceram quatro casos seguidos de mocks que nunca chegavam ao caso dificil
(tabela do diagnostico com 3 enderecos, ids todos com 6 caracteres, nenhum sensor
offline) e que obrigaram a edicoes a mao para se ver o defeito. Um fixture que
nao chega ao caso dificil nao prova nada sobre ele.

Depois da semeadura, os alarmes vivos dos sensores continuam a abrir e fechar
episodios reais pelo caminho normal.

## 7. Verificacao

Capturas no painel com toque injectado (`tools/tap.py` + `tools/snap.py`):

1. Tela vazia, antes de qualquer alarme
2. Tela cheia, com a sombra do scroll visivel
3. Fim da lista, com a sombra apagada
4. Contagem de transbordo no titulo (`50 de 60`)
5. Episodio em curso, com a duracao a crescer entre duas capturas
6. `sensor_id` longo a caber inteiro, e um mais longo ainda a truncar

## 8. Fora de escopo

- **Reconhecer no painel.** Arrasta quem assina (tier regulado, design §10.1)
- **Janela deslizante com carregamento por scroll** do arquivo do SD — feature
  futura pedida pelo Afonso. O rodape com contagem ja nasce a preparar-lhe o
  sitio: quando existir, a frase passa de "os mais antigos foram descartados"
  para "os mais antigos estao no SD" sem mexer no layout
- **Ler o arquivo de alarmes do SD.** Espera a T8
- **Filtrar por sensor ou por dia.** Com 50 episodios a lista le-se de relance;
  com a janela deslizante do SD passa a fazer sentido
