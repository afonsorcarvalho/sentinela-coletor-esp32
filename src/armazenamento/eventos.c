#include "armazenamento/eventos.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "esp_timer.h"
#include "rede/relogio.h"

/*
 * Roda ANTES de escrever, e nao depois: assim o teto e um limite de verdade
 * e nao "o teto mais uma linha". Uma geracao so — a segunda seria espaco
 * gasto para responder a uma pergunta que ninguem faz duas vezes.
 *
 * Consequencia aceita: se uma linha SOZINHA passasse do teto (nenhuma chama
 * este modulo com uma linha assim — sao mensagens de diagnostico curtas —
 * mas vale registar), o arquivo ficaria sempre acima do teto logo depois de
 * escrever, e a chamada SEGUINTE rodaria de novo, uma geracao por linha. Nao
 * e um ciclo que trava nada (cada chamada termina), so um .1 que nunca
 * acumula mais do que a ultima linha gigante — o mesmo "uma geracao so" de
 * sempre, levado ao limite.
 */
static void rodar_se_preciso(void) {
    FILE *f = fopen(EVENTOS_CAMINHO, "rb");
    if (!f) return;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fclose(f);
    if (n < EVENTOS_TECTO_BYTES) return;
    remove(EVENTOS_CAMINHO ".1");
    rename(EVENTOS_CAMINHO, EVENTOS_CAMINHO ".1");
}

void eventos_registrar(const char *fmt, ...) {
    if (!armazenamento_montado()) return;
    rodar_se_preciso();

    FILE *f = fopen(EVENTOS_CAMINHO, "ab");
    if (!f) return;

    char quando[40];
    if (relogio_iso8601(quando, sizeof quando) != 0) {
        snprintf(quando, sizeof quando, "uptime=%lld",
                 (long long)(esp_timer_get_time() / 1000));
    }
    fprintf(f, "%s | ", quando);

    va_list ap;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);

    fputc('\n', f);
    fclose(f);
}
