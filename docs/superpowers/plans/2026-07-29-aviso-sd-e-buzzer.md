# Aviso de cartao ausente e buzzer — plano de implementacao

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** O coletor deteccta a presenca do cartao SD nos dois sentidos, avisa no ecra quando ele falta, e faz soar um buzzer no DO0 com padroes distintos para alarme de sensor e para falha de sistema.

**Architecture:** A logica que decide se o buzzer esta ligado num dado instante e pura — sem hardware, sem FreeRTOS — e corre nos testes de host; o accionamento e uma tarefa fina de 50 ms que escreve no expansor CH422G. A deteccao do cartao entra no ciclo de coleta que ja corre a 1 Hz, sem tarefa nova.

**Tech Stack:** ESP-IDF 5.4, LVGL 9.2, PlatformIO (`env:coletor` no alvo, `env:native` no host), Unity.

**Spec:** [docs/superpowers/specs/2026-07-29-aviso-sd-e-buzzer-design.md](../specs/2026-07-29-aviso-sd-e-buzzer-design.md)

---

## Estrutura de ficheiros

| Ficheiro | Responsabilidade |
|----------|------------------|
| `src/aviso/padrao.h` (novo) | API da maquina de estados. Sem hardware |
| `src/aviso/padrao.c` (novo) | Fontes activas, politicas de silencio, padroes. **Testado no host** |
| `test/test_aviso/test_aviso.c` (novo) | Testes Unity do modulo puro |
| `src/aviso/buzzer.h` / `.c` (novos) | Tarefa de 50 ms + escrita do DO0. Fina |
| `src/armazenamento/sd.c` / `.h` | `armazenamento_reavaliar()` |
| `src/ui/ui.c` / `ui.h` | `ui_saida_isolada()`; barra de estado honesta; a faixa |
| `src/ui/ui_alarmes.c` | Botao `Silenciar` no cabecalho da coluna |
| `src/app/coleta.c` | Liga tudo: sonda o cartao, alimenta o aviso |
| `platformio.ini` | `padrao.c` no `build_src_filter` do `env:native` |

**Ordem:** 1-4 sao host puro (segundos por ciclo). 5-6 sao o cartao. 7-9 a UI. 10-11 o hardware do buzzer e a ligacao. 12 verificacao, 13 documentacao.

---

### Task 1: Modulo puro — fontes e prioridade

**Files:**
- Create: `src/aviso/padrao.h`, `src/aviso/padrao.c`, `test/test_aviso/test_aviso.c`
- Modify: `platformio.ini:35`

- [ ] **Step 1: O cabecalho**

`src/aviso/padrao.h`:

```c
/*
 * Decide se o buzzer esta ligado num dado instante. Sem hardware, sem FreeRTOS,
 * sem LVGL — so contas sobre o tempo.
 *
 * Isolado assim porque os erros deste modulo NAO SE OUVEM: um trio que vira
 * bipe, um padrao que nao reinicia, a prioridade trocada, um silencio que nunca
 * rearma. O ouvido nao distingue 200 de 250 ms; um teste distingue.
 *
 * Todo o tempo entra em ms como parametro. O modulo nunca le um relogio, o que
 * e o que torna os testes possiveis sem esperar de verdade.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

#define AVISO_MAX_SENSORES 24
#define AVISO_ID 48

/* Politica de silencio, por sensor. Vem da config do Odoo (T11); ate la todo o
 * sensor usa a B. */
typedef enum {
    AVISO_SILENCIO_REARMA = 0, /* B: cala 10 min, depois volta */
    AVISO_SILENCIO_ATE_SAIR,   /* C: cala ate a condicao sair e voltar */
} aviso_politica_t;

#define AVISO_REARME_MS (10U * 60U * 1000U)

void aviso_limpar(void);

/* Falha de sistema: hoje so "sem cartao". Nao se silencia. */
void aviso_sistema(int em_falha);

/* Borda de alarme de um sensor. Chamar sempre, nao so na transicao: o modulo
 * deteccta a borda sozinho, porque e nela que o silencio se rearma. */
void aviso_sensor(const char *sensor_id, int em_alarme, uint32_t agora_ms);

/* Politica daquele sensor. Sensor desconhecido fica registado com ela, para o
 * caso de a config chegar antes do primeiro alarme. */
void aviso_definir_politica(const char *sensor_id, aviso_politica_t politica);

/* O botao. Silencia todos os sensores que estao a tocar agora, cada um segundo
 * a sua politica. Nao toca na falha de sistema. */
void aviso_silenciar(uint32_t agora_ms);

/* 1 = buzzer ligado neste instante. Chamado a 50 ms. */
int aviso_buzzer_ligado(uint32_t agora_ms);

/* Para a UI decidir o rotulo do botao: 1 quando ha falha de sistema activa. */
int aviso_sistema_activo(void);
```

- [ ] **Step 2: Os testes que falham**

`test/test_aviso/test_aviso.c`:

```c
#include <unity.h>

#include "aviso/padrao.h"

void setUp(void) { aviso_limpar(); }
void tearDown(void) {}

/* Sem fontes nao ha som. Parece obvio e e o caso que uma maquina de estados mal
 * inicializada falha: fica no ultimo estado em vez de desligar. */
void test_sem_fontes_fica_calado(void) {
    for (uint32_t t = 0; t < 5000; t += 50) {
        TEST_ASSERT_EQUAL_INT(0, aviso_buzzer_ligado(t));
    }
}

/* Sensor: 200 ligado, 1800 desligado, ciclo de 2 s. */
void test_padrao_do_sensor(void) {
    aviso_sensor("CAM-01", 1, 0);

    TEST_ASSERT_EQUAL_INT(1, aviso_buzzer_ligado(0));
    TEST_ASSERT_EQUAL_INT(1, aviso_buzzer_ligado(199));
    TEST_ASSERT_EQUAL_INT(0, aviso_buzzer_ligado(200));
    TEST_ASSERT_EQUAL_INT(0, aviso_buzzer_ligado(1999));
    /* Segundo ciclo. */
    TEST_ASSERT_EQUAL_INT(1, aviso_buzzer_ligado(2000));
    TEST_ASSERT_EQUAL_INT(0, aviso_buzzer_ligado(2200));
}

/* Sistema: trio de 100/100 e depois 2400 de silencio. Ciclo de 3 s. */
void test_padrao_do_sistema(void) {
    aviso_sistema(1);

    TEST_ASSERT_EQUAL_INT(1, aviso_buzzer_ligado(0));    /* bipe 1 */
    TEST_ASSERT_EQUAL_INT(0, aviso_buzzer_ligado(100));
    TEST_ASSERT_EQUAL_INT(1, aviso_buzzer_ligado(200));  /* bipe 2 */
    TEST_ASSERT_EQUAL_INT(0, aviso_buzzer_ligado(300));
    TEST_ASSERT_EQUAL_INT(1, aviso_buzzer_ligado(400));  /* bipe 3 */
    TEST_ASSERT_EQUAL_INT(0, aviso_buzzer_ligado(500));
    /* Silencio ate ao fim do ciclo. */
    TEST_ASSERT_EQUAL_INT(0, aviso_buzzer_ligado(1500));
    TEST_ASSERT_EQUAL_INT(0, aviso_buzzer_ligado(2999));
    /* Recomeca. */
    TEST_ASSERT_EQUAL_INT(1, aviso_buzzer_ligado(3000));
}

/* Com as duas fontes toca SO o sistema: dois padroes sobrepostos nao se
 * distinguem, e a falta de prova e o problema maior. */
void test_sistema_ganha_ao_sensor(void) {
    aviso_sensor("CAM-01", 1, 0);
    aviso_sistema(1);

    /* Em t=300 o padrao do sensor estaria calado e o do sistema a bipar. */
    TEST_ASSERT_EQUAL_INT(0, aviso_buzzer_ligado(300));
    TEST_ASSERT_EQUAL_INT(1, aviso_buzzer_ligado(400));
    /* Em t=2200 o do sensor estaria calado, o do sistema tambem. */
    TEST_ASSERT_EQUAL_INT(0, aviso_buzzer_ligado(2200));
}

/* Ao sair a falha de sistema, o padrao do sensor recomeca do INICIO. Um bipe
 * cortado a meio le-se como avaria do proprio buzzer. */
void test_ao_sair_o_sistema_o_sensor_recomeca_do_inicio(void) {
    aviso_sensor("CAM-01", 1, 0);
    aviso_sistema(1);
    (void)aviso_buzzer_ligado(1000);

    aviso_sistema(0);
    /* t=5000 e o instante em que o sistema saiu: o sensor comeca aqui. */
    TEST_ASSERT_EQUAL_INT(1, aviso_buzzer_ligado(5000));
    TEST_ASSERT_EQUAL_INT(1, aviso_buzzer_ligado(5199));
    TEST_ASSERT_EQUAL_INT(0, aviso_buzzer_ligado(5200));
}

void test_sensor_que_sai_do_alarme_cala(void) {
    aviso_sensor("CAM-01", 1, 0);
    TEST_ASSERT_EQUAL_INT(1, aviso_buzzer_ligado(0));

    aviso_sensor("CAM-01", 0, 3000);
    TEST_ASSERT_EQUAL_INT(0, aviso_buzzer_ligado(3000));
    TEST_ASSERT_EQUAL_INT(0, aviso_buzzer_ligado(4000));
}

/* Dois sensores em alarme sao uma fonte so para o buzzer — ele nao sabe somar
 * padroes. Sair um deixa o outro a tocar. */
void test_dois_sensores_um_padrao(void) {
    aviso_sensor("CAM-01", 1, 0);
    aviso_sensor("AMB-02", 1, 0);
    TEST_ASSERT_EQUAL_INT(1, aviso_buzzer_ligado(0));

    aviso_sensor("CAM-01", 0, 100);
    TEST_ASSERT_EQUAL_INT(1, aviso_buzzer_ligado(2000));
}

void test_sistema_activo_para_a_ui(void) {
    TEST_ASSERT_EQUAL_INT(0, aviso_sistema_activo());
    aviso_sistema(1);
    TEST_ASSERT_EQUAL_INT(1, aviso_sistema_activo());
    aviso_sistema(0);
    TEST_ASSERT_EQUAL_INT(0, aviso_sistema_activo());
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_sem_fontes_fica_calado);
    RUN_TEST(test_padrao_do_sensor);
    RUN_TEST(test_padrao_do_sistema);
    RUN_TEST(test_sistema_ganha_ao_sensor);
    RUN_TEST(test_ao_sair_o_sistema_o_sensor_recomeca_do_inicio);
    RUN_TEST(test_sensor_que_sai_do_alarme_cala);
    RUN_TEST(test_dois_sensores_um_padrao);
    RUN_TEST(test_sistema_activo_para_a_ui);
    return UNITY_END();
}
```

- [ ] **Step 3: Ligar ao build de host**

Em `platformio.ini`, linha 35, acrescentar `+<aviso/padrao.c>` ao fim do
`build_src_filter` do `[env:native]`.

- [ ] **Step 4: Correr e confirmar que falha**

Run: `pio test -e native`
Expected: falha de compilacao — `aviso/padrao.h: No such file or directory`, e
depois `undefined reference to aviso_limpar` assim que o cabecalho existir.

- [ ] **Step 5: A implementacao**

`src/aviso/padrao.c`:

```c
#include "aviso/padrao.h"

#include <string.h>

#define SENSOR_ON_MS 200U
#define SENSOR_CICLO_MS 2000U

#define SIS_PULSO_MS 100U
#define SIS_PULSOS 3U
#define SIS_CICLO_MS 3000U

typedef struct {
    char sensor_id[AVISO_ID];
    int em_alarme;
    aviso_politica_t politica;
    int silenciado;          /* politica C, e tambem B enquanto o prazo durar */
    uint32_t silencio_ate_ms; /* so a politica B usa */
} sensor_t;

static sensor_t sensores[AVISO_MAX_SENSORES];
static size_t n_sensores;

static int sistema_em_falha;
/* Instante em que a fonte activa passou a ser o sensor. O padrao conta a partir
 * daqui e nao do zero absoluto, para recomecar do inicio quando o sistema sai. */
static uint32_t origem_sensor_ms;
static int havia_som_de_sensor;

void aviso_limpar(void) {
    memset(sensores, 0, sizeof sensores);
    n_sensores = 0;
    sistema_em_falha = 0;
    origem_sensor_ms = 0;
    havia_som_de_sensor = 0;
}

static sensor_t *achar(const char *sensor_id) {
    for (size_t i = 0; i < n_sensores; i++) {
        if (strcmp(sensores[i].sensor_id, sensor_id) == 0) return &sensores[i];
    }
    return NULL;
}

static sensor_t *achar_ou_criar(const char *sensor_id) {
    sensor_t *s = achar(sensor_id);
    if (s) return s;
    if (n_sensores >= AVISO_MAX_SENSORES) return NULL;
    s = &sensores[n_sensores++];
    memset(s, 0, sizeof *s);
    snprintf(s->sensor_id, sizeof s->sensor_id, "%s", sensor_id);
    s->politica = AVISO_SILENCIO_REARMA;
    return s;
}

void aviso_sistema(int em_falha) { sistema_em_falha = em_falha ? 1 : 0; }

int aviso_sistema_activo(void) { return sistema_em_falha; }

void aviso_definir_politica(const char *sensor_id, aviso_politica_t politica) {
    if (!sensor_id || !*sensor_id) return;
    sensor_t *s = achar_ou_criar(sensor_id);
    if (s) s->politica = politica;
}

void aviso_sensor(const char *sensor_id, int em_alarme, uint32_t agora_ms) {
    (void)agora_ms;
    if (!sensor_id || !*sensor_id) return;
    sensor_t *s = achar_ou_criar(sensor_id);
    if (!s) return;

    /* Borda de subida: a violacao nova volta a tocar em QUALQUER politica, mesmo
     * dentro dos 10 minutos de um silencio anterior. Calar a segunda violacao
     * seria esconder exactamente o que o tecnico pediu para saber. */
    if (em_alarme && !s->em_alarme) {
        s->silenciado = 0;
        s->silencio_ate_ms = 0;
    }
    s->em_alarme = em_alarme ? 1 : 0;
}

void aviso_silenciar(uint32_t agora_ms) {
    for (size_t i = 0; i < n_sensores; i++) {
        sensor_t *s = &sensores[i];
        if (!s->em_alarme) continue;
        s->silenciado = 1;
        /* So a B tem prazo. A C fica silenciada ate a borda de subida seguinte,
         * que e onde o aviso_sensor limpa isto. */
        s->silencio_ate_ms =
            (s->politica == AVISO_SILENCIO_REARMA) ? agora_ms + AVISO_REARME_MS : 0;
    }
}

/* Ha algum sensor a pedir som? Um silenciado nao conta, e um de politica B com o
 * prazo vencido volta a contar sozinho. */
static int algum_sensor_a_tocar(uint32_t agora_ms) {
    for (size_t i = 0; i < n_sensores; i++) {
        sensor_t *s = &sensores[i];
        if (!s->em_alarme) continue;
        if (s->silenciado && s->politica == AVISO_SILENCIO_REARMA &&
            (int32_t)(agora_ms - s->silencio_ate_ms) >= 0) {
            /* Prazo cumprido: rearma. A subtraccao com sinal trata a volta do
             * relogio; comparar `agora >= ate` directamente falharia na volta. */
            s->silenciado = 0;
        }
        if (!s->silenciado) return 1;
    }
    return 0;
}

int aviso_buzzer_ligado(uint32_t agora_ms) {
    if (sistema_em_falha) {
        /* O sistema tem prioridade e o padrao do sensor perde a origem: quando o
         * sistema sair, o sensor recomeca do inicio do ciclo. */
        havia_som_de_sensor = 0;
        uint32_t t = agora_ms % SIS_CICLO_MS;
        if (t >= SIS_PULSOS * 2U * SIS_PULSO_MS) return 0;
        /* Dentro do trio: liga nos pulsos pares, desliga nos impares. */
        return ((t / SIS_PULSO_MS) % 2U) == 0U;
    }

    if (!algum_sensor_a_tocar(agora_ms)) {
        havia_som_de_sensor = 0;
        return 0;
    }

    if (!havia_som_de_sensor) {
        havia_som_de_sensor = 1;
        origem_sensor_ms = agora_ms;
    }
    uint32_t t = (agora_ms - origem_sensor_ms) % SENSOR_CICLO_MS;
    return t < SENSOR_ON_MS;
}
```

Acrescentar `#include <stdio.h>` ao topo, para o `snprintf`.

- [ ] **Step 6: Correr e confirmar que passa**

Run: `pio test -e native`
Expected: PASS nos 8 testes do `test_aviso`, mais os que ja existiam.

- [ ] **Step 7: Commit**

```bash
git add src/aviso/padrao.h src/aviso/padrao.c test/test_aviso/test_aviso.c platformio.ini
git commit -m "feat(aviso): pattern state machine for the buzzer, host-tested"
```

---

### Task 2: Modulo puro — politica B, o rearme dos 10 minutos

**Files:** Modify `test/test_aviso/test_aviso.c`

- [ ] **Step 1: Os testes**

Acrescentar antes do `main`:

```c
/* B e o default: quem nunca recebeu config comporta-se como B. */
void test_default_e_rearmar(void) {
    aviso_sensor("CAM-01", 1, 0);
    aviso_silenciar(1000);

    TEST_ASSERT_EQUAL_INT(0, aviso_buzzer_ligado(2000));
    /* Um segundo antes do prazo, ainda calado. */
    TEST_ASSERT_EQUAL_INT(0, aviso_buzzer_ligado(1000 + AVISO_REARME_MS - 1000));
    /* Cumprido o prazo, volta. */
    TEST_ASSERT_EQUAL_INT(1, aviso_buzzer_ligado(1000 + AVISO_REARME_MS));
}

void test_politica_c_nao_rearma_com_o_tempo(void) {
    aviso_definir_politica("CAM-01", AVISO_SILENCIO_ATE_SAIR);
    aviso_sensor("CAM-01", 1, 0);
    aviso_silenciar(1000);

    /* Uma hora depois continua calado: a politica C so espera pela condicao. */
    TEST_ASSERT_EQUAL_INT(0, aviso_buzzer_ligado(1000 + 3600U * 1000U));
}

/* Sair e voltar e informacao nova: volta a tocar nas DUAS politicas. */
void test_borda_de_subida_rearma_qualquer_politica(void) {
    aviso_definir_politica("CAM-01", AVISO_SILENCIO_ATE_SAIR);
    aviso_sensor("CAM-01", 1, 0);
    aviso_silenciar(1000);
    TEST_ASSERT_EQUAL_INT(0, aviso_buzzer_ligado(2000));

    aviso_sensor("CAM-01", 0, 3000);  /* sai */
    aviso_sensor("CAM-01", 1, 4000);  /* volta */
    TEST_ASSERT_EQUAL_INT(1, aviso_buzzer_ligado(4000));
}

/* Silenciar nao alcanca quem nao estava a tocar: um sensor que entre em alarme
 * DEPOIS do toque tem de soar. */
void test_silenciar_nao_alcanca_alarme_futuro(void) {
    aviso_sensor("CAM-01", 1, 0);
    aviso_silenciar(1000);

    aviso_sensor("AMB-02", 1, 2000);
    TEST_ASSERT_EQUAL_INT(1, aviso_buzzer_ligado(2000));
}

/* O botao nao cala o sistema. E a razao de o rotulo dizer "(sensores)". */
void test_silenciar_nao_cala_o_sistema(void) {
    aviso_sistema(1);
    aviso_silenciar(1000);

    TEST_ASSERT_EQUAL_INT(1, aviso_buzzer_ligado(3000));
}
```

Registar no `main`:

```c
    RUN_TEST(test_default_e_rearmar);
    RUN_TEST(test_politica_c_nao_rearma_com_o_tempo);
    RUN_TEST(test_borda_de_subida_rearma_qualquer_politica);
    RUN_TEST(test_silenciar_nao_alcanca_alarme_futuro);
    RUN_TEST(test_silenciar_nao_cala_o_sistema);
```

- [ ] **Step 2: Correr**

Run: `pio test -e native`
Expected: PASS, 8 → 13 testes no `test_aviso`.

- [ ] **Step 3: Mutation probe — obrigatorio**

Estes testes correm contra codigo que ja existe, portanto passam a primeira.
**Um teste que nunca se viu falhar nao prova nada.** Para cada um, partir a
implementacao da maneira que ele deve apanhar, confirmar que falha, e repor:

- trocar `AVISO_SILENCIO_REARMA` por `AVISO_SILENCIO_ATE_SAIR` no default do
  `achar_ou_criar` → `test_default_e_rearmar` falha
- tirar o `s->politica == AVISO_SILENCIO_REARMA` do `algum_sensor_a_tocar` →
  `test_politica_c_nao_rearma_com_o_tempo` falha
- tirar o bloco da borda de subida do `aviso_sensor` →
  `test_borda_de_subida_rearma_qualquer_politica` falha
- tirar o `if (!s->em_alarme) continue;` do `aviso_silenciar` →
  `test_silenciar_nao_alcanca_alarme_futuro` falha

Confirmar `git diff src/aviso/padrao.c` vazio antes de commitar. Se algum teste
sobreviver a mutacao, dizer qual e porque — isso vale mais do que um passe limpo.

- [ ] **Step 4: Commit**

```bash
git add test/test_aviso/test_aviso.c
git commit -m "test(aviso): pin both silence policies and the re-arm edge"
```

---

### Task 3: Deteccao do cartao

**Files:** Modify `src/armazenamento/sd.h`, `src/armazenamento/sd.c`

- [ ] **Step 1: A API**

Em `src/armazenamento/sd.h`, a seguir a `armazenamento_montado()`:

```c
/*
 * Sonda o cartao e actualiza o estado. Chamar de 5 em 5 s, nao mais: o CS vive
 * atras do expansor I2C, portanto cada transaccao SPI carrega latencia de I2C.
 *
 * Devolve 1 se o estado MUDOU nesta chamada — quem chama so mexe na UI e no
 * buzzer na transicao, nao a cada sonda.
 */
int armazenamento_reavaliar(void);
```

- [ ] **Step 2: A implementacao**

Em `src/armazenamento/sd.c`, no fim:

```c
/*
 * Duas perguntas diferentes, com custos diferentes:
 *
 * - Saiu? O CMD13 do sdmmc_get_status devolve erro se ninguem responde. Nao
 *   monta nada nem abre ficheiros — e a pergunta barata, e a que se faz no caso
 *   comum (cartao presente).
 * - Entrou? So tentando montar. Nao ha pino de deteccao nesta placa (ver
 *   HARDWARE.md §6: so MOSI/SCK/MISO e o CS), portanto nao ha alternativa.
 *
 * Quando a T8 escrever a cada leitura, a remocao passa a ser detectada de graca
 * pela escrita a falhar, que e o instante que interessa. Esta sonda fica so para
 * a insercao.
 */
int armazenamento_reavaliar(void) {
    int antes = montado;

    if (montado) {
        if (sdmmc_get_status(cartao) != ESP_OK) {
            ESP_LOGW(TAG, "cartao deixou de responder — desmontado");
            /* Desmontar de verdade: deixar o VFS montado sobre um cartao que ja
             * la nao esta faz a escrita seguinte bloquear em vez de falhar. */
            esp_vfs_fat_sdcard_unmount(SD_PONTO_MONTAGEM, cartao);
            cartao = NULL;
            montado = 0;
        }
    } else {
        /* Silenciar o log da tentativa falhada: sem cartao isto corre de 5 em 5
         * segundos para sempre, e encheria a consola de ruido que nao e novidade
         * nenhuma. O aviso ja esta no ecra. */
        esp_log_level_t antes_nivel = esp_log_level_get(TAG);
        esp_log_level_set(TAG, ESP_LOG_NONE);
        (void)armazenamento_montar_sd();
        esp_log_level_set(TAG, antes_nivel);
        if (montado) ESP_LOGI(TAG, "cartao inserido");
    }

    return montado != antes;
}
```

Confirmar que `esp_log.h` ja esta incluido no ficheiro; se nao, acrescentar.

- [ ] **Step 3: Compilar**

Run: `pio run -e coletor`
Expected: SUCCESS.

- [ ] **Step 4: Commit**

```bash
git add src/armazenamento/sd.h src/armazenamento/sd.c
git commit -m "feat(sd): detect the card leaving and arriving, not just at boot"
```

---

### Task 4: A barra de estado deixa de mentir

**Files:** Modify `src/ui/ui.h`, `src/ui/ui.c`

- [ ] **Step 1: A assinatura**

Em `src/ui/ui.h`, trocar a declaracao de `ui_atualizar_status`:

```c
/* `dia` no formato "DD/MM" e `hora` em "HH:MM:SS". A barra superior mostra so a
 * hora; o `dia` existe porque o historico de alarmes carimba episodios que
 * atravessam a meia-noite, e "14:03" sozinho nao distingue ontem de hoje.
 *
 * `sd_ok` a falso escreve "sem cartao" a vermelho em vez do espaco livre: sem
 * isto o `sd_livre_kb` fica a zero na falha e a barra mostra "0 MB", o que se le
 * como cartao CHEIO — o problema oposto. */
void ui_atualizar_status(int wifi_ok, int mqtt_ok, int sd_ok,
                         unsigned long sd_livre_kb,
                         const char *dia, const char *hora);
```

- [ ] **Step 2: O corpo**

Em `src/ui/ui.c`, na funcao `ui_atualizar_status`, trocar a linha do `rot_sd`:

```c
    if (sd_ok) {
        lv_label_set_text_fmt(rot_sd, LV_SYMBOL_SD_CARD " %lu MB", sd_livre_kb / 1024UL);
        lv_obj_set_style_text_color(rot_sd, lv_color_hex(COR_TEXTO_FRACO), 0);
    } else {
        lv_label_set_text(rot_sd, LV_SYMBOL_SD_CARD " sem cartao");
        lv_obj_set_style_text_color(rot_sd, lv_color_hex(COR_ALARME), 0);
    }
```

e actualizar a assinatura da definicao para bater com o cabecalho.

- [ ] **Step 3: Os chamadores**

Ha dois. Em `src/app/coleta.c`:

```c
        ui_atualizar_status(wifi_ligado(), mqtt_ligado(), armazenamento_montado(),
                            sd_livre, dia, hora);
```

Em `src/ui/ui_mock.c`:

```c
        ui_atualizar_status(1, 1, 1, 7 * 1024 * 1024, "28/07", "14:32:07");
```

Confirmar com `grep -rn ui_atualizar_status src/` que nao ha mais nenhum.

- [ ] **Step 4: Compilar**

Run: `pio run -e coletor`
Expected: SUCCESS. `too few arguments` quer dizer que ficou um chamador por
actualizar.

- [ ] **Step 5: Commit**

```bash
git add src/ui/ui.h src/ui/ui.c src/app/coleta.c src/ui/ui_mock.c
git commit -m "fix(ui): a missing card no longer reads as a full one"
```

---

### Task 5: A faixa de aviso

**Files:** Modify `src/ui/ui.h`, `src/ui/ui.c`

- [ ] **Step 1: A API**

Em `src/ui/ui.h`:

```c
/* Faixa vermelha no topo, por cima de tudo. Idempotente: chamar com o mesmo
 * estado repetidamente nao faz nada. */
void ui_aviso_sem_cartao(int sem_cartao);
```

- [ ] **Step 2: A faixa**

Em `src/ui/ui.c`, acrescentar junto aos outros estaticos da UI:

```c
static lv_obj_t *faixa_aviso;
```

E esta funcao antes do `ui_iniciar`:

```c
/*
 * Na lv_layer_top() e nao na tela: as telas cheias (diagnostico, historico,
 * configuracao) sao objectos opacos de 800x480 que tapam TUDO, barra incluida.
 * Uma faixa na camada de conteudo ficava escondida exactamente quando o tecnico
 * esta a investigar porque e que nao ha dados.
 *
 * O texto diz a CONSEQUENCIA e nao o facto. O facto — "sem cartao" — ja esta na
 * barra; o que faz alguem agir e saber que as leituras nao estao a ser gravadas.
 *
 * Sem botao para dispensar, de proposito: um aviso que se pode calar e um aviso
 * que se cala, e este marca perda de prova.
 */
void ui_aviso_sem_cartao(int sem_cartao) {
    ui_lock();
    if (!faixa_aviso) {
        faixa_aviso = lv_obj_create(lv_layer_top());
        lv_obj_set_size(faixa_aviso, UI_LARGURA_PAINEL, 32);
        lv_obj_align(faixa_aviso, LV_ALIGN_TOP_MID, 0, 0);
        lv_obj_set_style_bg_color(faixa_aviso, lv_color_hex(COR_ALARME_FUNDO), 0);
        lv_obj_set_style_bg_opa(faixa_aviso, LV_OPA_COVER, 0);
        lv_obj_set_style_border_color(faixa_aviso, lv_color_hex(COR_ALARME), 0);
        lv_obj_set_style_border_width(faixa_aviso, 1, 0);
        lv_obj_set_style_radius(faixa_aviso, 0, 0);
        lv_obj_set_style_pad_all(faixa_aviso, 0, 0);
        /* Sem CLICKABLE: a faixa nao rouba o toque ao que estiver por baixo. */
        lv_obj_remove_flag(faixa_aviso, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_remove_flag(faixa_aviso, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_t *r = ui_rotulo(faixa_aviso,
                                LV_SYMBOL_WARNING
                                "  SEM CARTAO SD - as leituras NAO estao a ser gravadas",
                                &lv_font_montserrat_16, COR_ALARME);
        lv_obj_center(r);
        lv_obj_add_flag(faixa_aviso, LV_OBJ_FLAG_HIDDEN);
    }
    if (sem_cartao) {
        lv_obj_remove_flag(faixa_aviso, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(faixa_aviso, LV_OBJ_FLAG_HIDDEN);
    }
    ui_unlock();
}
```

- [ ] **Step 3: Compilar**

Run: `pio run -e coletor`
Expected: SUCCESS.

- [ ] **Step 4: Commit**

```bash
git add src/ui/ui.h src/ui/ui.c
git commit -m "feat(ui): banner that survives the full-screen views"
```

---

### Task 6: O botao Silenciar

**Files:** Modify `src/ui/ui_alarmes.c`

**ATENCAO — contrato de tarefas.** O `aviso_silenciar` vai ser chamado da tarefa
do LVGL, enquanto o `aviso_sensor` corre na tarefa de coleta e o
`aviso_buzzer_ligado` na do buzzer. Sao tres tarefas em dois nucleos sem trava.
O modulo ja ordena as escritas para que uma leitura parcial nao perca o pedido
(ver o contrato no `padrao.h`), mas **ler esse contrato antes de mexer aqui** —
foi escrito depois de a revisao mostrar uma interleaving concreta que engolia o
toque em vez de o atrasar.

- [ ] **Step 1: O botao**

Em `src/ui/ui_alarmes.c`, acrescentar o include no topo:

```c
#include "aviso/padrao.h"
```

Acrescentar aos estaticos:

```c
static lv_obj_t *botao_silenciar, *rot_silenciar;
```

O handler, antes de `ui_alarmes_criar`:

```c
static void ao_tocar_silenciar(lv_event_t *ev) {
    (void)ev;
    aviso_silenciar(ui_agora_ms());
}

/*
 * Com falha de sistema activa o botao diz-se impotente em vez de fingir: o
 * alarme de sistema nao se cala (spec D8), e um botao que parece calar e nao
 * cala destroi a confianca em todos os outros botoes do painel.
 */
static void atualizar_rotulo_silenciar(void) {
    if (!rot_silenciar) return;
    lv_label_set_text(rot_silenciar,
                      aviso_sistema_activo() ? "Silenciar (sensores)" : "Silenciar");
}
```

Dentro de `ui_alarmes_criar`, logo a seguir ao `rot_titulo`:

```c
    botao_silenciar = lv_obj_create(coluna);
    lv_obj_set_size(botao_silenciar, UI_LARGURA_COL_ALARMES - 8, 30);
    lv_obj_align(botao_silenciar, LV_ALIGN_TOP_LEFT, 0, 22);
    ui_estilo_cartao(botao_silenciar);
    lv_obj_add_flag(botao_silenciar, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(botao_silenciar, ao_tocar_silenciar, LV_EVENT_CLICKED, NULL);
    rot_silenciar = ui_rotulo(botao_silenciar, "Silenciar",
                              &lv_font_montserrat_16, COR_TEXTO);
    lv_obj_center(rot_silenciar);
```

- [ ] **Step 2: A fita desce**

O botao ocupa 30 px por baixo do titulo. Procurar em `ui_alarmes_criar` o
`lv_obj_align` da `janela` (a area que contem a fita) e somar 38 ao seu `y`, e
subtrair 38 da sua altura, para o botao nao ficar por cima dos cartoes.

Anotar no relatorio os valores antes e depois.

- [ ] **Step 3: Manter o rotulo actualizado**

Na funcao que ja actualiza o titulo com a contagem (`lv_label_set_text_fmt(rot_titulo, "ALARMES  [%d]", ...)`),
acrescentar a seguir:

```c
    atualizar_rotulo_silenciar();
```

- [ ] **Step 4: Compilar**

Run: `pio run -e coletor`
Expected: SUCCESS.

- [ ] **Step 5: Commit**

```bash
git add src/ui/ui_alarmes.c
git commit -m "feat(ui): Silenciar button that admits what it cannot silence"
```

---

### Task 7: A porta para o DO0

**Files:** Modify `src/ui/ui.h`, `src/ui/ui.c`

- [ ] **Step 1: A API**

Em `src/ui/ui.h`, a seguir a `ui_exio_sd_cs`:

```c
/*
 * Saidas digitais isoladas DO0/DO1 (OC0/OC1 do CH422G, comando 0x23).
 * `indice` 0 ou 1.
 *
 * Vive aqui pela mesma razao que o ui_exio_sd_cs: a UI e dona do CH422G porque
 * e ela que o inicializa no arranque do painel, e o expansor tem de estar de pe
 * antes de qualquer outra coisa. Esta e a porta estreita para quem so precisa de
 * uma saida.
 */
void ui_saida_isolada(int indice, int ligado);
```

- [ ] **Step 2: A implementacao**

Em `src/ui/ui.c`, junto aos outros defines do CH422G:

```c
#define CH422G_SAIDA_OD 0x23
```

Junto aos handles:

```c
static i2c_master_dev_handle_t ch422g_od;
static uint8_t estado_od;
```

Dentro de `i2c_iniciar()`, a seguir aos dois `adicionar_dispositivo` que ja
existem:

```c
    adicionar_dispositivo(CH422G_SAIDA_OD, &ch422g_od);
```

E a funcao, junto ao `ui_exio_sd_cs`:

```c
void ui_saida_isolada(int indice, int ligado) {
    if (!ch422g_od || indice < 0 || indice > 1) return;
    uint8_t bit = (uint8_t)(1u << indice);
    if (ligado) {
        estado_od |= bit;
    } else {
        estado_od &= (uint8_t)~bit;
    }
    /* Sem ESP_ERROR_CHECK: uma falha de I2C aqui nao pode derrubar o aparelho.
     * Um buzzer mudo e mau; um coletor em panico por causa do buzzer e pior. */
    (void)i2c_master_transmit(ch422g_od, &estado_od, 1, 100);
}
```

- [ ] **Step 3: Compilar**

Run: `pio run -e coletor`
Expected: SUCCESS.

- [ ] **Step 4: Commit**

```bash
git add src/ui/ui.h src/ui/ui.c
git commit -m "feat(placa): narrow door to the isolated DO outputs"
```

---

### Task 8: A tarefa do buzzer

**Files:** Create `src/aviso/buzzer.h`, `src/aviso/buzzer.c`

- [ ] **Step 1: O cabecalho**

`src/aviso/buzzer.h`:

```c
/*
 * Acciona o DO0 segundo o que o aviso/padrao.c decidir. Fina de proposito: toda
 * a decisao esta no modulo puro, aqui so ha o relogio e a escrita.
 */
#pragma once

void buzzer_iniciar(void);
```

- [ ] **Step 2: A tarefa**

`src/aviso/buzzer.c`:

```c
#include "aviso/buzzer.h"

#include "aviso/padrao.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "ui/ui.h"

#define BUZZER_DO 0
#define PASSO_MS 50

/*
 * Tarefa propria e nao um temporizador do LVGL: o buzzer tem de tocar com a UI
 * encravada, e e nessa altura que mais importa. Prioridade acima da do LVGL (2)
 * pela mesma razao.
 *
 * 50 ms e a resolucao que o trio de 100 ms exige — com 100 ms de passo o
 * primeiro bipe podia cair inteiro entre duas amostras.
 */
static void tarefa_buzzer(void *arg) {
    (void)arg;
    int anterior = -1;
    while (1) {
        uint32_t agora = (uint32_t)(esp_timer_get_time() / 1000);
        int ligado = aviso_buzzer_ligado(agora);
        /* So escrever na transicao: cada escrita e uma transaccao I2C a competir
         * com o touch e com o CS do cartao. A 50 ms seriam 20 por segundo sem
         * necessidade nenhuma. */
        if (ligado != anterior) {
            ui_saida_isolada(BUZZER_DO, ligado);
            anterior = ligado;
        }
        vTaskDelay(pdMS_TO_TICKS(PASSO_MS));
    }
}

void buzzer_iniciar(void) {
    /* Garantir silencio no arranque: um aparelho que apita durante o boot ensina
     * o instalador a ignorar o buzzer no primeiro minuto de vida. */
    ui_saida_isolada(BUZZER_DO, 0);
    xTaskCreate(tarefa_buzzer, "buzzer", 2048, NULL, 4, NULL);
}
```

- [ ] **Step 3: Compilar**

Run: `pio run -e coletor`
Expected: SUCCESS.

- [ ] **Step 4: Commit**

```bash
git add src/aviso/buzzer.h src/aviso/buzzer.c
git commit -m "feat(aviso): 50ms task driving DO0 from the pure pattern module"
```

---

### Task 9: Ligar tudo no ciclo de coleta

**Files:** Modify `src/app/coleta.c`, `src/app/main.c`

- [ ] **Step 1: Os includes**

Em `src/app/coleta.c`, acrescentar:

```c
#include "aviso/padrao.h"
```

- [ ] **Step 2: A sonda do cartao**

Em `src/app/coleta.c`, junto ao `#define PERIODO_MS 1000`:

```c
/* 5 s: quem acaba de meter o cartao fica a olhar para o ecra, e 30 s le-se como
 * avariado. Menos do que isto paga latencia de I2C sem necessidade — o CS do
 * cartao vive no expansor. */
#define SD_VERIFICA_CICLOS 5
```

E dentro do ciclo, junto ao bloco que ja usa `ciclos % 30`:

```c
        if (ciclos % SD_VERIFICA_CICLOS == 0) {
            (void)armazenamento_reavaliar();
        }
        /* A faixa e o buzzer alimentam-se TODOS OS CICLOS, e nao so na transicao
         * que o reavaliar devolve. A barra de estado ja se actualiza a cada
         * segundo a partir do armazenamento_montado(); se a faixa so mudasse na
         * transicao, as duas passavam a poder discordar — e a que discorda e a
         * que ninguem esta a olhar. Uma fonte, um ritmo.
         * As duas chamadas sao baratas e idempotentes: escrever a mesma flag no
         * LVGL nao redesenha nada. */
        {
            int sem_cartao = !armazenamento_montado();
            ui_aviso_sem_cartao(sem_cartao);
            aviso_sistema(sem_cartao, (uint32_t)(esp_timer_get_time() / 1000));
        }
```

**Atencao a ordem:** o `++ciclos` ja acontece no `if (++ciclos % 30 == 0)` que la
esta. Se este bloco novo ficar ANTES desse, tem de usar `ciclos` sem incrementar;
o mais seguro e po-lo LOGO A SEGUIR ao bloco dos 30 s, para nao haver dois sitios
a incrementar. Confirmar lendo o codigo.

- [ ] **Step 3: Alimentar os alarmes de sensor**

No mesmo ficheiro, onde ja se chama `ui_alarme_mostrar` / `ui_alarme_esconder`,
acrescentar a chamada gemea ao aviso:

```c
            if (s_estado[i].em_alarme) {
                /* ... o ui_alarme_mostrar que ja la esta ... */
                aviso_sensor(s_canais[i].sensor_id, 1);
            } else {
                /* ... o ui_alarme_esconder que ja la esta ... */
                aviso_sensor(s_canais[i].sensor_id, 0);
            }
```

- [ ] **Step 4: Estado inicial**

Em `src/app/main.c`, a seguir ao bloco que monta o SD e antes do
`coleta_iniciar()`:

```c
    /* Estado inicial do aviso, antes de a primeira sonda correr: sem isto o
     * ecra so diria a verdade cinco segundos depois do arranque. */
    ui_aviso_sem_cartao(!armazenamento_montado());
    aviso_sistema(!armazenamento_montado());
    buzzer_iniciar();
```

E os includes `#include "aviso/buzzer.h"` e `#include "aviso/padrao.h"`.

- [ ] **Step 5: Compilar e gravar**

Run: `pio run -e coletor -t upload --upload-port COM9`

**ATENCAO ao offset.** O uploader do PlatformIO grava em `0x10000` e a tabela de
particoes deste projecto poe a app em `0x20000` — a placa arranca em ciclo com
`No bootable app partitions`. Confirmar a linha `Wrote ... at 0x...` do upload.
Se disser `0x10000`, gravar a app a mao:

```
& "$env:USERPROFILE\.platformio\penv\Scripts\python.exe" -m esptool --chip esp32s3 \
    --port COM9 --baud 921600 write_flash 0x20000 .pio\build\coletor\firmware.bin
```

- [ ] **Step 6: Commit**

```bash
git add src/app/coleta.c src/app/main.c
git commit -m "feat: wire card detection and the buzzer into the collection loop"
```

---

### Task 10: Verificacao no hardware

**Files:** Create `docs/capturas/aviso-sem-cartao.png`

Com a placa gravada e o cartao inserido:

- [ ] **Step 1: Estado normal**

```
python tools/snap.py COM9 /tmp/com-cartao.png
```
Expected: barra mostra `NNN MB`, sem faixa vermelha.

- [ ] **Step 2: Remover o cartao a quente**

Tirar o cartao. Esperar 6 s.

```
python tools/snap.py COM9 docs/capturas/aviso-sem-cartao.png
```
Expected: barra mostra `sem cartao` a vermelho, faixa vermelha no topo com
`SEM CARTAO SD - as leituras NAO estao a ser gravadas`, **e o buzzer a fazer o
trio a cada 3 s**.

- [ ] **Step 3: A faixa por cima de uma tela cheia**

```
python tools/tap.py COM9 TAP 8 300
python tools/tap.py COM9 TAP 138 64
python tools/snap.py COM9 /tmp/faixa-sobre-diag.png
```
Expected: o ecra de diagnostico aberto **com a faixa vermelha ainda visivel por
cima**. Esta e a captura que justifica a `lv_layer_top()`; se a faixa
desaparecer aqui, a decisao D3 nao foi implementada.

- [ ] **Step 4: Reinserir**

Meter o cartao. Esperar 6 s.
Expected: faixa some, barra volta a mostrar os MB, buzzer cala.

- [ ] **Step 4b: Se o DO0 nao fizer nada — o OD_EN**

**Fazer este passo PRIMEIRO se o buzzer estiver mudo**, antes de procurar o
defeito no software.

O `HARDWARE.md` §5.1 documenta o byte de modo do CH422G (`0x24`) com um bit
`0x04` chamado **OD_EN**, e o arranque actual escreve `0x24 <- 0x01` (so o
IO_OE), portanto o OD_EN esta **desligado**. A documentacao nao diz se o comando
`0x23` depende dele, e o `CH422G.h` da Waveshare que ela cita nao esta no repo.

Nao foi adivinhado de proposito: ligar o bit as cegas mexe na sequencia de
arranque do painel, e trocar um buzzer mudo por um painel morto e um mau
negocio.

O teste, em `src/ui/ui.c`, na funcao `resetar_painel_e_toque`:

```c
    ch422g_escrever(ch422g_modo, CH422G_MODO_IO_OE | 0x04); /* + OD_EN */
```

Gravar e confirmar **as duas coisas**: que o buzzer passa a soar E que o painel
continua a subir com a imagem certa. Se o painel morrer, reverter — e ai a
saida isolada precisa de outra abordagem, e vale a pena ler o esquematico.

Registar o resultado no `HARDWARE.md` §5.1 de qualquer maneira: a duvida ficou
documentada, a resposta tambem tem de ficar.

- [ ] **Step 5: O padrao, medido**

Ligar o buzzer ao osciloscopio, ou instrumentar `ui_saida_isolada` com um
`ESP_LOGI` temporario que imprima `esp_timer_get_time()` a cada transicao, e
conferir os intervalos:
- sistema: `100, 100, 100, 100, 100, 100, 2400` ms
- sensor: `200, 1800` ms

**A ouvido nao serve** — 200 e 250 ms soam iguais, e um padrao errado que soa
plausivel e pior do que um que nao soa. Remover o `ESP_LOGI` temporario depois.

- [ ] **Step 6: Commit**

```bash
git add docs/capturas/aviso-sem-cartao.png
git commit -m "docs: hardware capture of the missing-card warning"
```

---

### Task 11: Documentacao

**Files:** Modify `TODO.md`, `docs_sentinela/2-DESIGN.md`, `docs_sentinela/1-HANDOFF-LEIA-PRIMEIRO.md`, `docs/UI.md`

- [ ] **Step 1: Corrigir o design**

`docs_sentinela/2-DESIGN.md:212` e `1-HANDOFF-LEIA-PRIMEIRO.md:165` poem
**"buzzer/LED"** fora da v1. O buzzer entrou. Trocar por "LED" nos dois sitios e
acrescentar uma nota a dizer que o buzzer passou a fazer parte da v1 em
2026-07-29, com link para o spec. Um design que contradiz o codigo deixa de ser
lido.

- [ ] **Step 2: TODO.md**

Mover para `## Feito` com data, referindo o spec e o plano, os quatro estados
verificados no vidro, e o que ficou de fora: a marca "sem lastro" no MQTT (T10) e
o `politica_silencio` vindo do Odoo (T11).

- [ ] **Step 3: Commit**

```bash
git add TODO.md docs_sentinela/2-DESIGN.md docs_sentinela/1-HANDOFF-LEIA-PRIMEIRO.md docs/UI.md
git commit -m "docs: record the buzzer entering v1, against the design that excluded it"
```

---

## Auto-revisao do plano

**Cobertura do spec:**

| Requisito | Task |
|---|---|
| D1 deteccao nos dois sentidos | 3 |
| D2 sonda de 5 s | 9 |
| D3 faixa na `lv_layer_top()` | 5, verificada na 10 step 3 |
| D4 coleta continua | nao ha task: e o comportamento actual, nada a mudar |
| D5 DO0 = OD0 do CH422G | 7 |
| D6 padroes distintos | 1 |
| D7 sistema ganha | 1 |
| D8 politicas B/C, sistema nao se cala | 2, 6 |
| D9 tarefa de 50 ms | 8 |
| §1 barra a mentir | 4 |
| §6 botao Silenciar | 6 |
| §7 verificacao | 10 |
| §9 design a corrigir | 11 |

**Consistencia de nomes:** `aviso_*` para o modulo puro, `buzzer_*` para a
tarefa, `ui_saida_isolada` para a porta do hardware,
`armazenamento_reavaliar` para a sonda. `aviso_sistema()` escreve e
`aviso_sistema_activo()` le — nomes proximos de proposito, e a UI so usa o
segundo.

**Riscos conhecidos:**

1. **A Task 6 mexe no layout da coluna de alarmes sem eu ter medido.** O botao
   ocupa 30 px que hoje sao da fita. O passo 2 manda ajustar a `janela`, mas os
   valores exactos tem de sair da leitura do ficheiro — nao os inventei. Se a
   fita ficar cortada, e ai.
2. **`sdmmc_get_status` com o cartao removido a meio de uma transaccao** pode
   demorar o timeout do SPI em vez de falhar depressa. Se a sonda bloquear o
   ciclo de coleta, mede-se e passa-se a sonda para uma tarefa propria — nao
   antes, porque hoje nao ha prova de que aconteca.
3. **O `politica_silencio` nao tem quem o defina** ate a T11. A Task 2 testa a
   politica C, mas em campo todo o sensor sera B. E deliberado.
