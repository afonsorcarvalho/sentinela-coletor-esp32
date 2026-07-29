#include "aviso/padrao.h"

#include <stdio.h>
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
    int silenciado;
    uint32_t silencio_ate_ms;
} sensor_t;

static sensor_t sensores[AVISO_MAX_SENSORES];
static size_t n_sensores;

static int sistema_em_falha;
/* Instante em que a fonte activa passou a ser o sensor. O padrao conta a partir
 * daqui e nao do zero absoluto, para recomecar do inicio quando o sistema sai. */
static uint32_t origem_sensor_ms;
static int havia_som_de_sensor;
/* O mesmo para o sistema, fixado na borda de entrada em falha. Sem isto o trio
 * contava do zero absoluto e a entrada a meio de um ciclo cortava o primeiro
 * bipe: a t=450 saia um chirp de 50 ms e depois 2,4 s de nada. */
static uint32_t origem_sistema_ms;

void aviso_limpar(void) {
    memset(sensores, 0, sizeof sensores);
    n_sensores = 0;
    sistema_em_falha = 0;
    origem_sensor_ms = 0;
    havia_som_de_sensor = 0;
    origem_sistema_ms = 0;
}

static sensor_t *achar(const char *sensor_id) {
    for (size_t i = 0; i < n_sensores; i++) {
        /* Compara so o que cabe: o snprintf guarda AVISO_ID-1 caracteres, e um
         * strcmp completo nunca casaria com a propria entrada truncada — cada
         * chamada criava mais uma ate encher a tabela. Ver AVISO_ID. */
        if (strncmp(sensores[i].sensor_id, sensor_id, AVISO_ID - 1) == 0) {
            return &sensores[i];
        }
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

void aviso_sistema(int em_falha, uint32_t agora_ms) {
    int novo = em_falha ? 1 : 0;
    if (novo && !sistema_em_falha) origem_sistema_ms = agora_ms;
    sistema_em_falha = novo;
}

int aviso_sistema_activo(void) { return sistema_em_falha; }

void aviso_definir_politica(const char *sensor_id, aviso_politica_t politica) {
    if (!sensor_id || !*sensor_id) return;
    sensor_t *s = achar_ou_criar(sensor_id);
    if (s) s->politica = politica;
}

void aviso_sensor(const char *sensor_id, int em_alarme) {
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
        /* Esta guarda e REDUNDANTE e fica de proposito. Silenciar um sensor
         * calado nao se consegue observar de fora: o `silenciado` so e lido
         * dentro do `if (em_alarme)` do algum_sensor_a_tocar, e a borda de
         * subida limpa-o antes de ele chegar a contar. Nenhum teste a pode
         * matar — nao vale a pena tentar escrever um, e ja se tentou.
         * Fica porque torna esta funcao correcta por si so: quem a ler nao tem
         * de ir confirmar um invariante noutra funcao para perceber que ela nao
         * silencia o que nao esta a tocar. */
        if (!s->em_alarme) continue;
        /* So a B tem prazo. A C fica com 0 — "sem prazo" — e espera pela borda
         * de subida seguinte, que e onde o aviso_sensor limpa isto.
         * Um prazo que caia exactamente em 0 vira 1: o 0 e o sentinela de "sem
         * prazo" e um B que aterrasse la comportava-se como C. */
        if (s->politica == AVISO_SILENCIO_REARMA) {
            uint32_t ate = agora_ms + AVISO_REARME_MS;
            s->silencio_ate_ms = ate ? ate : 1U;
        } else {
            s->silencio_ate_ms = 0;
        }
        /* O prazo e publicado ANTES do flag, de proposito — ver o cabecalho. */
        s->silenciado = 1;
    }
}

/* Ha algum sensor a pedir som? Um silenciado nao conta, e um de politica B com o
 * prazo vencido volta a contar sozinho. */
static int algum_sensor_a_tocar(uint32_t agora_ms) {
    for (size_t i = 0; i < n_sensores; i++) {
        sensor_t *s = &sensores[i];
        if (!s->em_alarme) continue;
        /* O prazo 0 e "sem prazo", nao "prazo vencido ha 49 dias": um sensor
         * silenciado sob a politica C que o T11 passe depois para B tem de
         * continuar calado ate sair do alarme, nao voltar a tocar no tick a
         * seguir a troca. */
        if (s->silenciado && s->politica == AVISO_SILENCIO_REARMA &&
            s->silencio_ate_ms != 0 &&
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
        uint32_t t = (agora_ms - origem_sistema_ms) % SIS_CICLO_MS;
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
