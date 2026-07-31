#ifndef ARMAZENAMENTO_SD_H
#define ARMAZENAMENTO_SD_H

/*
 * Cartao SD por SPI, montado em /sdcard.
 *
 * O SD e arquivo permanente, nao buffer (design §"SD e arquivo permanente"):
 * o Pi puxa os ficheiros, e a rotacao so acontece acima dos ~90%. Por isso
 * NUNCA se formata em falha de montagem — um cartao que nao monta pode ser um
 * cartao com prova la dentro.
 */

/* O env:native redefine isto para um directorio local, porque o
 * armazenamento/arquivo.c monta caminhos a partir daqui e os seus testes de
 * host precisam de escrever algures que exista. No alvo nada muda. */
#ifndef SD_PONTO_MONTAGEM
#define SD_PONTO_MONTAGEM "/sdcard"
#endif

/* 0 em sucesso. Nao formata nada em caso de falha. Tem de ser chamado DEPOIS de
 * ui_iniciar(), que e quem cria o barramento I2C e o expansor do CS. */
int armazenamento_montar_sd(void);

/*
 * FOTOGRAFIA, nao reserva. Entre o 1 que isto devolve e o fopen da linha
 * seguinte, o armazenamento_reavaliar noutra tarefa pode ter corrido os ganchos
 * e estar ja dentro do unmount. Quem abre ficheiros nao se defende com isto: o
 * seu gancho tem de, alem de fechar o que tem aberto, marcar-se como fechado
 * para o negocio sob a trava DELE, para que a abertura seguinte falhe em vez de
 * correr. Isto serve para acender avisos no ecra, nao para decidir abrir.
 */
int armazenamento_montado(void);

/*
 * Sonda o cartao e actualiza o estado. Chamar de 5 em 5 s, nao mais: o CS vive
 * atras do expansor I2C, portanto cada transaccao SPI carrega latencia de I2C.
 *
 * Devolve 1 se o estado MUDOU nesta chamada — quem chama so mexe na UI e no
 * buzzer na transicao, nao a cada sonda.
 *
 * BLOQUEIA o chamador. Com cartao presente e um CMD13, microssegundos. SEM
 * cartao percorre a escada de frequencias inteira da montagem, e cada degrau
 * paga um vTaskDelay(20 ms) entre os dois CMD0 que a entrada em modo SPI exige
 * — da ordem da centena de milissegundos por sonda. Nao chamar do contexto do
 * LVGL nem de qualquer callback com prazo; quer tarefa propria.
 *
 * Pode correr em paralelo com quem le ou escreve ficheiros — uma trava interna
 * serializa o barramento comando a comando (o CS mora num expansor I2C e nao no
 * SPI, ver o sd.c) — mas com um limite: se ESTA chamada desmontar, quem tiver
 * ficheiros abertos perde-os debaixo dos pes. Por isso os ganchos abaixo.
 *
 * A escada de frequencias nao prende as outras tarefas: a trava larga entre
 * comandos, incluindo por cima do vTaskDelay de cada degrau, e com o cartao
 * fora quem tentar escrever leva -1 na hora em vez de esperar. A centena de
 * milissegundos e tempo desta tarefa, nao das outras.
 */
int armazenamento_reavaliar(void);

/*
 * Gancho chamado IMEDIATAMENTE ANTES de o armazenamento_reavaliar desmontar o
 * cartao, e so nesse caminho. Quem tem ficheiros abertos fecha-os aqui.
 *
 * Existe porque o esp_vfs_fat_sdcard_unmount liberta o FIL por baixo de
 * qualquer FILE* que continue aberto: o descritor fica com ar de valido e a
 * escrita seguinte — ou o proprio fclose — passa por memoria que ja nao e dele.
 * O arquivo diario mantem dois descritores abertos entre linhas de proposito
 * (reabrir custa reler e re-verificar o dia inteiro), portanto nao havia como
 * ele adivinhar o instante da remocao a tempo.
 *
 * REGISTAR NO ARRANQUE, antes de existir a tarefa que chama o reavaliar. Nao na
 * entrada da tarefa que vai usar o cartao, que e o sitio onde apetece po-lo:
 * esta lista nao tem trava nenhuma, e escreve-la enquanto o reavaliar a percorre
 * noutra tarefa e uma corrida. Ate 2 ganchos; o excedente e recusado com log, e
 * o seu dono ficaria com descritores pendurados no desmontar.
 *
 * Correm por ordem de registo, na tarefa de quem chamou reavaliar e
 * sincronamente. Um gancho de outra tarefa fecha os ficheiros DELA a partir
 * daqui: pode bloquear enquanto essa tarefa acaba a leitura que tem em curso, o
 * que e exactamente o que se quer — desmontar por cima dela e que nao pode.
 *
 * Fechar nao chega: ver o aviso do armazenamento_montado() sobre a janela da
 * ABERTURA seguinte, e a geracao abaixo, que e como se fecha essa janela sem
 * ficar com um flag pegajoso.
 */
void armazenamento_ao_desmontar(void (*cb)(void));

/*
 * Contador que sobe a cada montagem. Nao e informativo: e a peca que torna o
 * aviso do armazenamento_montado() accionavel.
 *
 * O gancho de desmontagem tem de recusar as aberturas SEGUINTES, senao a que
 * corre logo a seguir entra no unmount. Um booleano "estou fechado" resolve
 * isso e cria um problema pior: alguem tem de o vir limpar quando o cartao
 * voltar, e nao ha instante seguro para o fazer — limpa-lo cedo reabre a
 * janela, e quem so o limpa quando lhe calha esquece-se de o fazer e fica
 * fechado para sempre, sem nada partido a vista.
 *
 * Com a geracao nao ha nada para limpar. O gancho guarda a geracao em que
 * fechou, e a guarda da abertura e:
 *
 *     if (armazenamento_geracao() == a_geracao_em_que_fechei) recusar;
 *
 * Enquanto o cartao estiver fora o numero nao muda e a guarda recusa; a
 * remontagem incrementa-o e reabre o modulo sozinha. Monotono, sem dono, e sem
 * caminho nenhum que precise de correr para o estado voltar ao normal.
 *
 * Comeca em 0 e a primeira montagem poe 1, portanto um dono que inicialize o
 * seu "fechei na geracao 0" fica correctamente fechado ate haver cartao.
 */
unsigned armazenamento_geracao(void);

/*
 * DUAS COISAS QUE O FatFs AQUI NAO FAZ, para quem vier ler ficheiros deste
 * cartao enquanto a coleta escreve (sdkconfig.coletor:1376, FS_LOCK=0):
 *
 *  - Nao controla abertura duplicada. Abrir o arquivo do dia para leitura
 *    enquanto ele esta aberto para escrita passa sem uma queixa.
 *  - O tamanho congela na abertura. O f_size vem do FIL, que so aprende o que
 *    havia no momento do open: quem servir o arquivo do dia serve o tamanho de
 *    entao, enquanto a coleta continua a acrescentar linhas por baixo. Para um
 *    download isso e uma virtude (o ficheiro nao cresce a meio da transferencia)
 *    desde que o tamanho anunciado seja o mesmo que se serve.
 */

/* Espaco do volume. Devolve 0 em sucesso; nao mexe nas saidas em erro. */
int armazenamento_espaco_kb(unsigned long *livre_kb, unsigned long *total_kb);

/*
 * Acrescenta uma linha (o '\n' e posto aqui) e forca a ida ao cartao antes de
 * devolver. O contrato manda flush por linha: uma leitura que ficou em cache e
 * uma leitura que nao existe se a energia falhar, e a cadeia de hash do dia
 * seguinte nao a poderia reconstruir.
 */
int armazenamento_anexar_linha(const char *caminho, const char *linha);

#endif
