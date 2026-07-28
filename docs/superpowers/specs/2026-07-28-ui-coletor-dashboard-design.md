# UI do coletor — dashboard, navegação e alarmes

**Data:** 28/07/2026
**Status:** aprovado, pronto para plano de implementação
**Escopo:** telas do firmware do coletor ESP32-S3-Touch-LCD-4.3B — dashboard de sensores, navegação, coluna de alarmes. Não cobre leitura de sensores, gravação no SD nem MQTT.

> **Relação com os documentos existentes.** Este spec **substitui** a Task 13 step 3 e a Task 14 step 3 do plano `docs_sentinela/3-PLANO-IMPLEMENTACAO.md`, e detalha o que o design `docs_sentinela/2-DESIGN.md` §6 descreve em uma tabela. O bring-up do painel (T13 steps 1–2) já está feito e não é revisitado aqui.

---

## 1. Problema

O design original descreve o dashboard como "grid de tiles por sensor". Isso funciona com 6 sensores e desmonta-se com 24: os tiles encolhem até não se lerem, ou a tela rola e esconde metade da instalação sem avisar.

Um coletor típico tem **12 sensores**. O N4AIB16 tem 16 canais por dispositivo e o barramento aceita vários dispositivos, então o intervalo possível é grande e o layout tem de escalar sem código novo por instalação.

Segundo problema, que só apareceu ao desenhar: um dashboard que pagina no tempo **esconde alarmes**. Com 12 sensores a 1 por página e 8 s por página, um sensor entra em alarme e fica invisível por até 96 s.

---

## 2. Decisões

| # | Decisão | Alternativas descartadas e por quê |
|---|---|---|
| U1 | **Densidade configurável** (1, 4, 6, 12 tiles por página), default **4**. Páginas = `ceil(N / densidade)` | Layout automático por contagem de sensores tira do cliente a escolha entre "ler de longe" e "ver tudo", que depende da sala, não do número |
| U2 | **Carrossel automático** das páginas, intervalo configurável | Só deslize manual deixa o painel parado na página 1 para sempre — ninguém volta lá para deslizar |
| U3 | **Coluna de alarmes à direita, 160 px (20%)**, presente **apenas** quando há alarme não reconhecido | Coluna fixa paga 20% da largura o tempo todo por uma lista que, num sistema saudável, está vazia quase sempre |
| U4 | **Esteira contínua** na coluna quando os alarmes não cabem | Lista com barra de rolagem exige alguém a rolar; num painel que ninguém toca, os alarmes de baixo nunca são vistos |
| U5 | **Cartão de alarme sem botão** — toque no cartão abre modal (futuro) | Botão de 150×24 px é alvo impossível com luva. O cartão inteiro tem 160×64 px |
| U6 | **Gaveta lateral à esquerda com puxador visível**, para Diagnóstico/Configuração | Deslize entre telas na horizontal colidia com a paginação do dashboard; gaveta à direita colidia com a coluna de alarmes; gesto sem puxador é invisível para quem nunca viu o painel |
| U7 | **Alarme manda no carrossel**: salta para a página do sensor e segura | Sem isto, U2 esconde exatamente o que interessa ver |
| U8 | **Toque congela todo o movimento** — carrossel e esteira | Alvo em movimento faz abrir o alarme errado, e num painel de alarmes o engano é caro |
| U9 | **Tema escuro industrial**, estado nunca comunicado só por cor | Fundo claro cansa em sala escura e faz o vermelho de alarme competir com o resto |
| U10 | **O overlay vermelho de alarme deixa de existir** | Com U3 o alarme já está visível e acionável; o overlay tapava os sensores que ainda estavam bons |

---

## 3. Geometria

Painel de **800×480**. Alturas fixas:

```
┌────────────────────────────────────────────────────┐
│ barra superior                              44 px  │
├──┬──────────────────────────────────┬──────────────┤
│p │                                  │   coluna de  │
│u │            grade                 │   alarmes    │  400 px
│x │                                  │   160 px     │
│  │                                  │  (condicional)│
├──┴──────────────────────────────────┴──────────────┤
│ rodapé                                      36 px  │
└────────────────────────────────────────────────────┘
  16 px
```

Largura útil da grade:

| Estado | Conta | Largura |
|---|---|---|
| Sem alarme por reconhecer | `800 − 16` | **784 px** |
| Com alarme por reconhecer | `800 − 16 − 160` | **624 px** |

**Barra superior:** WiFi, MQTT, SD livre à esquerda; hora à direita.
**Rodapé:** `coletor_id` à esquerda; `PAINEL n/m` e os pontos das páginas à direita.
**Puxador:** 16 px, coluna própria à esquerda, sempre visível, com marca vertical central. Responde a toque **e** a arrasto.

### 3.1 Densidades

Com alarme presente (o caso apertado, 624 px de grade):

| Densidade | Grade | Tile | Fonte do valor | Distância de leitura |
|---|---|---|---|---|
Intervalo de 8 px entre tiles; larguras aproximadas.

| Densidade | Grade | Tile | Fonte do valor | Distância de leitura |
|---|---|---|---|---|
| 1 | 1×1 | 624×400 | **96 px** (fonte a gerar) | 6+ m |
| **4** (default) | 2×2 | 308×196 | **48 px** (embutida) | 3 m |
| 6 | 3×2 | ~203×196 | **40 px** (embutida) | 2 m |
| 12 | 4×3 | ~150×128 | **28 px** (embutida) | 1–1,5 m |

**Nota de implementação:** o LVGL traz Montserrat embutida até 48 px. A densidade 1 precisa de uma fonte gerada com `lv_font_conv` (Montserrat 96, apenas dígitos, sinal, ponto e as letras de unidade — não o alfabeto inteiro, que custaria dezenas de KB de flash sem uso).

**Sem alarme** a grade tem 784 px e os tiles crescem proporcionalmente; a fonte do valor **não muda** entre os dois estados. Fonte que muda de tamanho sozinha faz o painel parecer instável, e o ganho de legibilidade não compensa.

### 3.2 Conteúdo do tile

```
┌──────────────────────────┐
│ CAM-02            ACIMA  │  sensor_id · estado (só quando mau)
│                          │
│   -14.2                  │  valor, fonte grande
│                          │
│ -20.0 ... -15.0 C        │  faixa vigente
└──────────────────────────┘
```

Estados do tile:

| Estado | Fundo | Borda | Valor | Texto de estado |
|---|---|---|---|---|
| Normal | `#1E222B` | `#2A2E37`, 1 px | `#E8EAED` | *(vazio)* |
| Alarme | `#3B1D22` | `#F87171`, 2 px | `#F87171` | `ACIMA` / `ABAIXO` |
| Offline | `#1E222B` | `#6B7280`, 2 px | `#6B7280` | `sensor_offline` |

Tile normal **não escreve "OK"**. Ruído constante ensina o olho a ignorar, e depois o alarme também passa despercebido.

Sensor offline **mantém o último valor conhecido** em cinza, em vez de mostrar traço. O último valor é informação; o traço não é.

---

## 4. Paginação e carrossel

- Páginas = `ceil(n_sensores / densidade)`. Sensores distribuídos na ordem de registro.
- Deslize **horizontal** passa páginas. É o único eixo de navegação do dashboard.
- Carrossel avança automaticamente a cada `rotacao_s` (default **8 s**).
- **Uma única página não roda** e não mostra pontos. Movimento sem motivo distrai.
- **Toque congela** o carrossel. Retoma `retoma_s` (default **15 s**) após o último toque. Vale para toque em qualquer ponto da tela, não só sobre a grade.
- **Alarme novo** força a página do sensor afetado e segura lá por `retoma_s`, depois volta a rodar (U7) — **exceto se o dedo estiver na tela**.

**U7 contra U8, resolvido na implementação:** o spec original não dizia o que acontece quando um alarme chega enquanto alguém toca. Ganha o toque, e o alarme **não** salta. A justificação escrita do U8 é "alvo em movimento faz abrir o alarme errado", e uma página a saltar debaixo do dedo é precisamente esse dano. O alarme não se perde por não saltarmos: aparece na coluna, que existe para isso. Verificado por injeção de toque — com o carrossel congelado, dois alarmes entraram, a coluna apareceu e a grade refluiu, e a página ficou onde estava, incluindo um alarme de um sensor de outra página.

**Por que o carrossel volta a rodar em vez de ficar preso na página do alarme:** enquanto o reconhecimento não existir (§8), nenhum alarme sai da coluna por ação humana. Um carrossel que só destrava ao reconhecer ficaria parado para sempre no primeiro alarme, e os outros 11 sensores deixariam de ser vistos — trocando um problema de visibilidade por outro pior. O alarme continua visível na coluna depois de o carrossel seguir em frente, que é exatamente para isso que a coluna existe.

---

## 5. Coluna de alarmes

Aparece quando `n_alarmes_nao_reconhecidos > 0`; desaparece quando volta a zero. A grade reflui.

A mudança de layout é deliberada e é **sinal**: só acontece quando algo aconteceu, e o movimento periférico chama o olho de quem passa.

### 5.1 Cartão

```
┌────────────────┐
│ CAM-02         │  sensor_id
│ -14.2 C        │  valor e unidade
│ acima · 4 min  │  violação e tempo decorrido
└────────────────┘
   160 × 64 px
```

Sem botão. O cartão inteiro é o alvo de toque, e o toque abre o modal (§8).

### 5.2 Esteira

- Cabem **5 cartões** nos 400 px de altura (`64 + 8` de intervalo).
- Com 5 ou menos, ficam **parados**.
- Com mais de 5, rolam **continuamente** para cima, em laço, a `esteira_px_s` (default **32 px/s** — um cartão a cada 2 s).
- **Gradientes** no topo e no fundo da janela indicam que a lista continua fora da vista. Sem eles, 5 de 12 parecem 12 de 12, e alguém conclui que tratou de tudo.
- Alarme mais recente entra **em cima**.
- **Toque congela** a esteira (U8).
- Cabeçalho da coluna mostra a contagem total: `ALARMES  [12]`.

---

## 6. Gaveta lateral

- Puxador de 16 px na borda **esquerda**, permanente e visível.
- Abre por **arrasto da esquerda para a direita** ou por **toque** no puxador.
- Fecha por arrasto de volta, toque fora, ou toque no puxador.
- Largura aberta: **260 px**, sobre um véu escurecido do resto da tela.

Destinos:

| Item | Estado | Nota |
|---|---|---|
| Diagnóstico | ativo | T14 step 2 |
| Configuração | ativo | protegida por PIN; T14 step 4 |
| Histórico de alarmes | **tracejado, inativo** | futuro |
| Sobre | **tracejado, inativo** | futuro |

Rodapé da gaveta: `coletor_id`, versão de firmware, versão de config aplicada. É informação que o técnico procura e não tinha casa em nenhuma tela.

**Sobre os itens tracejados:** ficam visíveis para anunciar o que vem. Decisão reversível — se em campo se mostrarem mais irritantes que úteis, some-se.

---

## 7. Configuração

Chaves que descem do Odoo pela config retida (§5.3 do design). Todas com default regulatório embutido, para o painel nunca ficar sem tela por falta de config.

| Chave | Valores | Default |
|---|---|---|
| `ui.densidade` | `1`, `4`, `6`, `12` | `4` |
| `ui.rotacao_s` | `0` (desliga) ou `3`–`60` | `8` |
| `ui.retoma_s` | `5`–`120` | `15` |
| `ui.esteira_px_s` | `0` (desliga) ou `8`–`120` | `32` |
| `ui.pin_config` | 4 dígitos | `0000` |

Valor fora do domínio cai no default e registra aviso no diagnóstico — config errada não pode deixar o painel inutilizável.

Os defaults de `rotacao_s`, `retoma_s` e `esteira_px_s` são **palpites por afinar em campo**. É por isso que são configuráveis: o ritmo certo depende do corredor, e não se descobre na bancada.

---

## 8. Fora deste escopo

Adiado deliberadamente, com o desenho já preparado para receber:

- **Modal do alarme** — toque no cartão abre; mostra histórico do sensor, limites, duração, e o botão de reconhecer.
- **Reconhecimento** — o ato de reconhecer e o evento MQTT auditável que ele publica.
- **Página de histórico de alarmes** — onde os reconhecidos vão parar.
- **Tela "Sobre"**.

Até o modal existir, o toque no cartão **não faz nada** e nenhum alarme sai da coluna. Consequência a assumir: a coluna só encolhe quando o alarme **normaliza sozinho**.

---

## 9. Interfaces

Acrescentam-se às já definidas nas Tasks 13/14. Todas seguras de chamar de qualquer tarefa — pegam o mutex do LVGL por dentro.

```c
/* Config vinda do Odoo; aplicar reconstrói a grade. */
void ui_definir_densidade(int tiles_por_pagina);
void ui_definir_ritmo(unsigned rotacao_s, unsigned retoma_s, unsigned esteira_px_s);

/* Alimentam a coluna de alarmes. Já existiam na T14 com outro papel:
 * agora entram/saem da coluna em vez de mostrar/esconder overlay. */
void ui_alarme_mostrar(const char *sensor_id, double valor,
                       const char *tipo_violacao, unsigned long segundos);
void ui_alarme_esconder(const char *sensor_id);
```

Lógica pura, testável no host (`env:native`), sem LVGL:

```c
/* Quantas páginas para N sensores nesta densidade. */
size_t ui_calc_paginas(size_t n_sensores, int densidade);

/* Em que página cai um sensor — usado pelo salto do U7. */
size_t ui_calc_pagina_do_indice(size_t indice, int densidade);

/* Geometria da grade: linhas e colunas para a densidade. */
void ui_calc_grade(int densidade, int *colunas, int *linhas);

/* Largura útil da grade conforme a coluna de alarmes está presente. */
int ui_calc_largura_grade(int tem_alarme);
```

---

## 10. Verificação

**Nível 1 — host (`env:native`), sem hardware.** As quatro funções puras da §9. Casos que interessam: `n_sensores` zero; `n_sensores` não múltiplo da densidade (última página incompleta); densidade inválida caindo no default; sensor no limite entre páginas.

**Nível 2 — hardware, com dados falsos.** Um gerador alimenta `ui_atualizar_leitura` com a forma exata de `leitura_t` da T9, para que a troca pela fonte real não toque nas telas. Roteiro:

1. 12 sensores, densidade 4 → 3 páginas, carrossel a rodar.
2. Forçar um sensor fora de faixa → coluna aparece, grade reflui, carrossel salta para a página dele, segura `retoma_s` e volta a rodar com o alarme ainda na coluna.
3. Forçar 12 fora de faixa → esteira roda, gradientes visíveis nas duas bordas.
4. Tocar → tudo congela; largar → retoma após `retoma_s`.
5. Puxar a gaveta com a coluna de alarmes cheia → não há disputa de gesto.
6. Trocar a densidade em runtime → grade reconstrói sem reboot.
7. Sensor a `sensor_offline` → tile cinza mantendo o último valor.

**Não vale como verificação:** log de console dizendo que a tela foi desenhada. Estas telas precisam de olhos. O bring-up do painel já ensinou isso — o console dizia que o LVGL desenhou, e ninguém sabia se havia imagem.

---

## 11. Riscos

| Risco | Mitigação |
|---|---|
| Fonte de 96 px custa flash | Gerar só os glifos usados (dígitos, `-`, `.`, `C`, `%`, `bar`). Se ainda pesar, densidade 1 usa 48 px e perde-se alcance |
| Esteira contínua redesenha a cada frame e o painel RGB já consome muita banda | `esteira_px_s = 0` desliga. Medir FPS com 12 alarmes antes de fechar o default |
| Pool do LVGL (96 KB de SRAM interna) disputa com o mbedTLS da T10 | Se apertar, mover o pool para PSRAM via `LV_STDLIB_CLIB` — não cortar telas |
| Layout que reflui pode piscar na entrada/saída da coluna | Animar a largura da grade em vez de trocar de repente |
| Densidade 12 com sensor_id longo | Truncar com reticências; o `sensor_id` completo está no detalhe |
