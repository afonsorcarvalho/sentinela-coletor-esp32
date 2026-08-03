#include "app/motivo_reset.h"

/*
 * Tabela e nao switch: o compilador gera o mesmo, e um vetor indexado torna
 * obvio, a vista, que a ordem tem de ser a do esp_reset_reason_t. Um `case`
 * fora de ordem no meio de dezasseis passa despercebido numa revisao; uma
 * linha fora de ordem aqui nao.
 *
 * Os nomes sao os do enum sem o prefixo ESP_RST_, em maiusculas e sem espacos —
 * o mesmo vocabulario que o `prev_reset=POWERON(1)` do projeto irmao
 * FITADIGITAL grava no mesmo cartao. Quem ler os dois arquivos le a mesma
 * palavra para a mesma coisa.
 */
static const char *const NOMES[] = {
    "UNKNOWN",    /* 0  ESP_RST_UNKNOWN    */
    "POWERON",    /* 1  ESP_RST_POWERON    */
    "EXT",        /* 2  ESP_RST_EXT        */
    "SW",         /* 3  ESP_RST_SW         */
    "PANIC",      /* 4  ESP_RST_PANIC      */
    "INT_WDT",    /* 5  ESP_RST_INT_WDT    */
    "TASK_WDT",   /* 6  ESP_RST_TASK_WDT   */
    "WDT",        /* 7  ESP_RST_WDT        */
    "DEEPSLEEP",  /* 8  ESP_RST_DEEPSLEEP  */
    "BROWNOUT",   /* 9  ESP_RST_BROWNOUT   */
    "SDIO",       /* 10 ESP_RST_SDIO       */
    "USB",        /* 11 ESP_RST_USB        */
    "JTAG",       /* 12 ESP_RST_JTAG       */
    "EFUSE",      /* 13 ESP_RST_EFUSE      */
    "PWR_GLITCH", /* 14 ESP_RST_PWR_GLITCH */
    "CPU_LOCKUP", /* 15 ESP_RST_CPU_LOCKUP */
};

const char *motivo_reset_nome(int motivo) {
    /*
     * UM so teste, e cobre os dois lados do intervalo. O cast para `unsigned`
     * leva qualquer negativo para o topo do intervalo (-1 vira 4294967295),
     * portanto `>= teto` ja recusa tanto o -1 como o 37. Escrevi
     * `motivo < 0 || ...` primeiro; a ronda de mutacao apagou essa metade e
     * NENHUM teste ficou vermelho — era um guard que nao conseguia disparar.
     * Fica esta nota no lugar dele, senao a proxima revisao "corrige" a falta.
     */
    if ((unsigned)motivo >= sizeof NOMES / sizeof NOMES[0]) {
        return "?";
    }
    return NOMES[motivo];
}
