#ifndef ARMAZENAMENTO_ARQUIVO_H
#define ARMAZENAMENTO_ARQUIVO_H

#include <stdio.h>

#include "contrato/formato.h"

/*
 * Arquivo diario assinado no cartao — o que junta o formato congelado
 * (contrato/formato) a identidade do aparelho (crypto/assinador) e o poe em
 * cima do FatFs (armazenamento/sd).
 *
 * O dia vive num `.parcial` enquanto esta a ser escrito e so passa a `.txt` na
 * selagem. O sufixo NAO e decoracao: e o que diz ao Pi que ainda nao pode
 * levar o ficheiro, e e o que distingue "coletor a trabalhar" de "coletor que
 * caiu a meio" quando alguem olha para o cartao.
 *
 * Nome: `<data>_<hub_id>-<coletor_id>_<leituras|alarmes>[.pN].<parcial|txt>`. O
 * `.pN` so aparece da parte 2 em diante (N de 2 a ARQUIVO_PARTES_MAX): o dia
 * comum continua a produzir exatamente o nome de sempre. O segmento
 * `<hub>-<coletor>` e redundancia LEGIVEL, nao metadado — os dois ids
 * podem conter '-', portanto o nome nao e reversivel sem ambiguidade. A unica
 * verdade e o cabecalho assinado la dentro; nao escrever parser sobre o nome.
 *
 * CONVENCAO DE RETORNO: 0 em sucesso, negativo em erro. UM erro tem codigo
 * proprio porque nao e uma falha — e uma resposta que quem chama tem de saber
 * distinguir de "o cartao esta partido":
 */

/* O `.parcial` nao tem um `# hdr_sig:` completo, com o seu '\n', portanto nao
 * ha cabecalho de onde tirar a semente da cadeia.
 *
 * O caso comum e a energia ter-se ido DURANTE a criacao, e ai o ficheiro nao
 * contem mesmo nada verificavel — o arquivo_abrir so devolve depois de o
 * hdr_sig estar no cartao, portanto nenhuma linha de corpo pode existir a
 * frente dele. Mas ISTO NAO E EQUIVALENTE a "o ficheiro nao vale nada": um
 * unico byte trocado no '#' de uma linha de cabecalho da o mesmo erro num
 * ficheiro cheio de linhas assinadas. Por isso o arquivo_abrir nao escreve por
 * cima — poe o ficheiro de lado como `<nome>.corrompido` e comeca um novo. */
#define ARQUIVO_ERRO_SEM_CABECALHO (-3)

/*
 * SERIALIZACAO: nada aqui protege o SPI nem o expansor I2C que comanda o CS —
 * e ja nao precisa, o sd.c passou a travar o barramento por baixo (ver ORDEM
 * DAS TRAVAS em sd.c). Por isso um LEITOR noutra tarefa nao e problema deste
 * modulo.
 *
 * O que continua sem trava nenhuma e o ESTADO daqui: os descritores abertos
 * entre linhas e a cadeia de hash. Hoje e seguro porque quem escreve e quem
 * chama armazenamento_reavaliar() sao a MESMA tarefa (coleta). Uma segunda
 * tarefa a ESCREVER obriga a por uma trava aqui.
 */

typedef struct {
    char coletor_id[48];
    char hub_id[48];
    char cliente_id[48];
    char site_id[48];
    char firmware[16];
    char tz_offset[8];
    char data_atual[11];              /* "AAAA-MM-DD", vazio se nao ha ficheiro aberto */
    char hash[FORMATO_HASH_HEX];      /* ultimo elo da cadeia */
    unsigned seq;                     /* seq da PROXIMA linha */
    int tipo;                         /* 0 leituras, 1 alarmes */
    unsigned parte;                   /* 1 no dia comum; 2+ depois de uma anomalia */

    /* Privado. Nao estava na assinatura do plano; entrou porque o descritor tem
     * de sobreviver entre linhas (abrir/fechar por linha custa uma actualizacao
     * de directoria a cada leitura) e porque poe-lo num estatico do modulo
     * obrigaria a reabrir — e portanto a re-verificar o ficheiro inteiro — cada
     * vez que a coleta alternasse entre o arquivo de leituras e o de alarmes. */
    FILE *f;
} arquivo_t;

/*
 * Abre o dia para escrita, na primeira parte que ainda nao foi selada. Cria o
 * `.parcial` dessa parte com cabecalho canonico + `# hdr_sig:`, ou retoma um
 * que ja exista REPARANDO A CAUDA primeiro. Deixa `hash`, `seq`, `parte` e
 * `data_atual` prontos e o arquivo aberto em append.
 *
 * Um dia ja selado NAO e um beco: abre-se a parte seguinte, que continua a
 * cadeia da anterior (le-lhe o rodape para o `seq` e para a semente). Um
 * `.parcial` sem cabecalho completo nao da erro — e posto de parte (ver
 * ARQUIVO_ERRO_SEM_CABECALHO) e a parte arranca de novo.
 *
 * `origem` diz POR QUE esta parte esta a nascer, e so e usada quando a parte
 * nao e a primeira: e o que vai para o cabecalho assinado e o que o Hub le
 * para decidir auditoria. Passar FORMATO_ORIGEM_NORMAL no caminho comum.
 */
int arquivo_abrir(arquivo_t *a, const char *data_referencia, const char *origem);

/*
 * 1 se este dia ja tem alguma parte SELADA, 0 se nao (e 0 tambem quando o
 * cartao nao responde — ver abaixo).
 *
 * Existe para quem chama poder decidir a `origem` ANTES de abrir, que e a
 * unica altura em que ela ainda entra no cabecalho assinado. Depois do
 * arquivo_abrir o `a->parte` ja diz o mesmo, mas ai e tarde.
 *
 * Olha SO para a parte 1: as partes selam-se por ordem, portanto "a 1 esta
 * selada" e "ha alguma selada" sao a mesma pergunta. Varrer as 99 custava 99
 * stats num cartao FAT para responder ao que o primeiro ja respondeu.
 *
 * O cartao ilegivel devolve 0, e nao um terceiro valor, DE PROPOSITO: aqui o
 * pior que isso faz e nascer uma parte com `origem: normal` em vez de
 * `reabertura_pos_selagem`, e essa origem nem chega a ser emitida se a parte
 * for a 1. Quem nao pode adivinhar e o arquivo_abrir, e esse ja tem o seu
 * proprio guard — parar a coleta do dia por causa de um stat que falhou era
 * repetir o defeito que as partes encadeadas vieram fechar.
 */
int arquivo_dia_tem_selado(const arquivo_t *a, const char *data);

/*
 * Assina `hash_novo` e grava `linha_sem_sig|<sig>\n`, com fflush + fsync antes
 * de devolver — o contrato exige flush por linha, e uma leitura que ficou em
 * cache e uma leitura que nao existe se a energia falhar.
 *
 * `linha_sem_sig` e o que formato_linha_leitura/alarme produzem, ou seja ja
 * inclui o campo hash; `hash_novo` e o `novo_hash` da mesma chamada. O estado
 * do struct so avanca DEPOIS de o fsync devolver: se a gravacao falhou, a
 * cadeia em memoria nao pode ter seguido em frente sem o cartao.
 */
int arquivo_registrar_linha(arquivo_t *a, const char *linha_sem_sig,
                            const char *hash_novo);

/*
 * Sela a PARTE aberta (`a->parte`): repara a cauda, assina o hash_final, grava
 * o rodape ("total_linhas" ou "total_eventos", conforme `tipo`) e renomeia
 * `.parcial` -> `.txt`.
 *
 * `a->parte` tem de estar posta — um `arquivo_t` zerado a mao sela parte 0, que
 * nao existe, e isso e recusado com -1 em vez de renomear o arquivo errado.
 * O rodape leva o total do DIA e nao o da parte: numa parte 2+ o `seq` comeca
 * onde a anterior parou, portanto o total sai cumulativo e serve de
 * `seq_inicial` da parte seguinte.
 */
int arquivo_selar(arquivo_t *a);

/*
 * Fecha o descritor sem selar. Idempotente, e 0 se nao havia nada aberto.
 *
 * Obrigatorio antes de o cartao ser desmontado: o armazenamento_reavaliar()
 * chama esp_vfs_fat_sdcard_unmount() quando o cartao deixa de responder, e isso
 * liberta o FIL por baixo de um `a->f` que continua a parecer valido — a
 * escrita seguinte passa por um descritor morto. Selar tambem fecha; isto e
 * para quando NAO se quer selar (desligar, cartao removido).
 */
int arquivo_fechar(arquivo_t *a);

/*
 * Sela todos os `.parcial` DESTE coletor que nao sejam de `data_hoje`.
 * Equivale ao `recuperar_pendentes` do hub/arquivo_diario.py.
 *
 * Uma queda de energia deixa o dia por selar, e nada mais no sistema volta a
 * tocar-lhe: o `.parcial` diz ao Pi para nao o levar, portanto sem esta
 * varredura o dia fica preso no cartao para sempre. Chamar UMA VEZ no arranque,
 * depois de haver cartao, hora e identidade — os tres sao precisos: o nome do
 * ficheiro leva a data e os ids, e `data_hoje` e o que impede a varredura de
 * selar o dia que ainda esta a ser escrito.
 *
 * Sela TODAS as partes de cada dia orfao, e nao so a primeira: uma anomalia
 * seguida de queda de energia deixa a parte 1 selada e uma `.p2.parcial`
 * aberta, e olhar so para a 1 deixava-a presa no cartao para sempre.
 *
 * `modelo` so e lido para os ids e o `tz_offset`/`firmware`; o `tipo`, a
 * `parte`, a `data_atual` e o descritor sao postos por dentro. Devolve quantos
 * selou, ou -1 se nao conseguiu sequer ler o diretorio. Um `.parcial` que nao
 * consiga selar (sem cabecalho, por exemplo) e saltado com log — nao apaga nada.
 */
int arquivo_selar_orfaos(const arquivo_t *modelo, const char *data_hoje);

/*
 * Recalcula a cadeia do ficheiro linha a linha e TRUNCA a partir da primeira
 * que nao bate. Devolve o hash e o seq com que se retoma, e quantas linhas
 * foram deitadas fora.
 *
 * Onde a cadeia SEMEIA sai do proprio cabecalho do arquivo: no dia comum e o
 * hash do cabecalho canonico, como sempre; num cabecalho de parte 2+ (v4) sao
 * o `continua_de_hash` e o `seq_inicial` declarados la dentro, porque foi neles
 * que as linhas dessa parte encadearam. Semear no hash do cabecalho de uma
 * parte 2+ nao bate na primeira linha e trunca a parte inteira — o codigo que
 * existe para salvar a prova apagava-a.
 *
 * DIVERGENCIA DELIBERADA da referencia: o hub/arquivo_diario.py
 * (`reconstruir_estado`) confia no conteudo do ficheiro e limita-se a somar os
 * elos. Aqui nao se pode. No FatFs uma queda de energia entre a escrita do
 * sector e a actualizacao da FAT deixa cauda truncada ou lixo, e semear a
 * cadeia com isso produz um ficheiro que o validador do servidor recusa
 * inteiro, sem que nada deste lado de sinal. O custo e reler o dia ao arrancar;
 * o beneficio e que a prova que sobra e prova.
 */
int arquivo_reparar_cauda(const char *caminho, char hash_atual[FORMATO_HASH_HEX],
                          unsigned *proximo_seq, unsigned *linhas_descartadas);

#endif /* ARMAZENAMENTO_ARQUIVO_H */
