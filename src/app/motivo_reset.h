#ifndef APP_MOTIVO_RESET_H
#define APP_MOTIVO_RESET_H

/*
 * Nome curto do motivo do ultimo reset, para a linha do `arranques.txt`.
 *
 * Recebe `int` e nao `esp_reset_reason_t` DE PROPOSITO: assim este modulo e C
 * puro, nao inclui nada do IDF e roda no env:native. O chamador
 * (src/app/main.c) e quem faz o cast do esp_reset_reason().
 *
 * O preco dessa escolha e que os numeros do enum ficam duplicados no
 * test/test_motivo_reset — e la que esta escrito o que amarra o nome ao valor.
 *
 * Nunca devolve NULL nem string vazia: um motivo que o IDF acrescente amanha
 * sai como "?" e o chamador imprime o numero ao lado, o que basta para ir ao
 * esp_system.h.
 */
const char *motivo_reset_nome(int motivo);

#endif
