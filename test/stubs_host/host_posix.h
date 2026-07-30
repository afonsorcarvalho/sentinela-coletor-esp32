#ifndef STUB_HOST_POSIX_H
#define STUB_HOST_POSIX_H

/*
 * O bocado de POSIX que o host nao tem, para o src/armazenamento/arquivo.c
 * compilar no env:native. Incluir ANTES do arquivo.c.
 *
 * Isto vivia em `-Dfsync=_commit -include io.h` no platformio.ini, o que punha
 * o env:native inteiro dependente do Windows. Aqui fica atras do mesmo
 * #ifdef _WIN32 que o teste ja usa para o mkdir, e num host POSIX o ficheiro
 * nao faz nada — o fsync de la serve.
 *
 * So o fsync precisa disto: o ftruncate ja vem declarado no unistd.h desta
 * toolchain.
 */
#if defined(_WIN32)
#include <io.h>
#define fsync(fd) _commit(fd)
#endif

#endif
