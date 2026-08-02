#include "armazenamento/eventos.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "esp_timer.h"
#include "rede/relogio.h"

/*
 * Roda ANTES de escrever, e nao depois: quem for ler o cartao encontra sempre
 * os eventos mais recentes no eventos.log. Rodando depois, a chamada que passa
 * do teto deixa o .log com zero bytes e tudo o que interessa no .1 — quem
 * puxasse so o .log levava um arquivo vazio. Em troca, o .log em repouso pode
 * ficar uma linha acima do teto; e a linha, nao o teto, que da a folga.
 *
 * Uma geracao so — a segunda seria espaco gasto para responder a uma pergunta
 * que ninguem faz duas vezes.
 *
 * Consequencia aceita: se uma linha SOZINHA passasse do teto (nenhuma chama
 * este modulo com uma linha assim — sao mensagens de diagnostico curtas —
 * mas vale registrar), o arquivo ficaria sempre acima do teto logo depois de
 * escrever, e a chamada SEGUINTE rodaria de novo, uma geracao por linha. Nao
 * e um ciclo que trava nada (cada chamada termina), so um .1 que nunca
 * acumula mais do que a ultima linha gigante — o mesmo "uma geracao so" de
 * sempre, levado ao limite.
 *
 * O tamanho sai do `stat` e nao de um fopen/fseek/ftell/fclose: e uma chamada
 * em vez de quatro, nao deixa descritor por fechar em caminho de erro nenhum,
 * e e o mesmo que o arquivo.c ja usa para a mesma pergunta.
 */
static void rodar_se_preciso(void) {
    struct stat st;
    if (stat(EVENTOS_CAMINHO, &st) != 0 || st.st_size < EVENTOS_TECTO_BYTES) return;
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
        /* Com unidade: o publico disto e quem le o cartao dias depois, e um
         * numero cru nao diz se sao segundos, milissegundos ou ticks. */
        snprintf(quando, sizeof quando, "uptime=%lldms",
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
