/*
 * Servidor FTP read-only. O porque de existir esta no ftpd.h; a gramatica dos
 * comandos esta no ftpd_proto.c e nao se repete aqui.
 *
 * Este ficheiro tem tres responsabilidades e mais nenhuma:
 *   - sockets (controlo, passivo de dados) e a tarefa que os serve;
 *   - as cinco respostas que o ftpd_proto nao pode dar porque dependem de
 *     IP/porta (227), de tamanho (213/150) e do canal de dados;
 *   - cumprir o contrato do cartao escrito no armazenamento/sd.h.
 *
 * O contrato do cartao e a parte que se estraga em silencio, e esta toda em
 * "estado partilhado com o gancho" mais abaixo. Ler isso antes de mexer.
 */
#include <dirent.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <sys/stat.h>
#include <time.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "esp_log.h"
#include "lwip/sockets.h"

#include "armazenamento/sd.h"
#include "rede/ftpd.h"
#include "rede/ftpd_proto.h"

static const char *TAG = "ftpd";

/* Tudo o que se serve esta debaixo do ponto de montagem, e o ftp_proto ja
 * prende os caminhos a esta raiz — o `pendente` chega aqui pronto a abrir. */
#define RAIZ SD_PONTO_MONTAGEM

#define BLOCO 4096
/* Um cliente que abre a ligacao e desaparece nao pode prender a sessao para
 * sempre: sem isto o proximo pedido do Pi ficava a bater numa porta ocupada por
 * um morto. Vale tambem para o send, que com o par ausente so falharia depois
 * das retransmissoes do TCP. */
#define INACTIVIDADE_S 60
/* Depois do 227 o cliente liga-se em milissegundos; 20 s e ja generoso. */
#define ESPERA_DADOS_S 20

/* 33 e 65 sao o FTP_USER_MAX (32) e o FTP_SENHA_MAX (64) do ui_config.c mais o
 * terminador — sao esses os limites que a tela de provisionamento impoe ao que
 * chega ao NVS. Alargar o campo na UI sem alargar isto nao parte nada de forma
 * visivel: o snprintf do ftpd_iniciar trunca calado e o sintoma e um login que
 * falha sem uma linha a dizer porque. Os dois numeros andam juntos. */
static char s_user[33];
static char s_senha[65];
/* Um so socket de escuta em todo o modulo, aberto no ftpd_iniciar e nunca
 * fechado. Estatico e nao passado de funcao em funcao porque e mesmo um
 * singleton, e quem precisa dele (o drenar das segundas ligacoes) esta no fundo
 * dos lacos de transferencia. */
static int s_escuta = -1;

/* ---------------------------------------------------------------------------
 * Estado partilhado com o gancho de desmontagem — o contrato do sd.h
 *
 * A trava e so sobre ESTE estado. O barramento ja esta serializado por dentro
 * (transaccao_com_cs) e o FatFs do IDF e reentrante, portanto ler enquanto a
 * coleta escreve nao precisa de trava nenhuma.
 *
 * O armazenamento_montado() e uma FOTOGRAFIA: entre o 1 que devolve e o fopen
 * da linha seguinte o cartao pode ja ter sido desmontado. Por isso:
 *
 *   - o gancho larga o que estiver aberto e guarda a GERACAO em que fechou,
 *     SOB ESTA TRAVA;
 *   - toda a ABERTURA (fopen, opendir, stat) corre SOB ESTA MESMA TRAVA e
 *     recusa enquanto a geracao for a mesma em que se fechou.
 *
 * Isso fecha a janela dos dois lados: ou o gancho chega primeiro e a abertura
 * seguinte falha, ou a abertura chega primeiro e o gancho espera por ela — e
 * espera e o que se quer, porque desmontar por cima de um descritor aberto e
 * que nao pode.
 *
 * A geracao (sd.h) em vez de um booleano porque um booleano precisa de alguem
 * que o venha limpar, e nao ha instante seguro para isso. A primeira versao
 * disto limpava-o num tique do accept ao ver o cartao desmontado — e o tique
 * NAO CORRE durante uma sessao. Bastava o cartao saltar e voltar enquanto o Hub
 * puxava para o modulo ficar a responder 550 a tudo ate ao reboot, com prova a
 * bordo que ninguem conseguia levar. Com a geracao nao ha nada para limpar: a
 * remontagem incrementa-a e reabre isto sozinha.
 * ------------------------------------------------------------------------ */
static SemaphoreHandle_t s_trava;
static FILE *s_f;   /* ficheiro em transferencia */
static DIR *s_dir;  /* directorio em listagem */
static unsigned s_ger_fechada; /* 0 = fechado ate haver primeira montagem */

static void trancar(void) { xSemaphoreTake(s_trava, portMAX_DELAY); }
static void destrancar(void) { xSemaphoreGive(s_trava); }

/* So com a trava na mao. */
static int aberto_ao_negocio(void) {
    return armazenamento_geracao() != s_ger_fechada && armazenamento_montado();
}

static void ao_desmontar(void) {
    trancar();
    s_ger_fechada = armazenamento_geracao();
    if (s_f) {
        ESP_LOGW(TAG, "cartao removido a meio de uma transferencia");
        fclose(s_f);
        s_f = NULL;
    }
    if (s_dir) {
        closedir(s_dir);
        s_dir = NULL;
    }
    destrancar();
}

/* Buffers estaticos e nao da pilha: com uma sessao de cada vez nao ha
 * reentrancia que os partilhe, e 4 KB na pilha de uma tarefa que ja desce ao
 * FatFs e ao lwip era pedir para medir mal. Nada disto vai a PSRAM: o painel
 * RGB ja lhe come a largura de banda. */
static char s_bloco[BLOCO];
static char s_caminho[FTP_CAMINHO_MAX + 256]; /* raiz + d_name (LFN ate 255) */
static char s_linha_lst[FTP_CAMINHO_MAX + 320];

/* ---------------------------------------------------------------------------
 * Cartao, sempre atraves destas quatro
 * ------------------------------------------------------------------------ */

/*
 * Abre para leitura e devolve o tamanho CONGELADO na abertura (sd.h: com
 * FS_LOCK=0 o f_size vem do FIL e nao cresce mais), ou -1.
 *
 * E esse numero que se anuncia e esse numero que se serve — o arquivo do dia
 * continua a crescer por baixo, e um download que anunciasse um tamanho e
 * entregasse outro seria indistinguivel de um download truncado.
 */
static long abrir_leitura(const char *caminho) {
    long tam = -1;
    trancar();
    /* O fopen fica DENTRO da trava: e isso que impede o gancho de correr entre
     * a guarda e a abertura. */
    if (aberto_ao_negocio()) {
        s_f = fopen(caminho, "rb");
        if (s_f) {
            if (fseek(s_f, 0, SEEK_END) == 0 && (tam = ftell(s_f)) >= 0 &&
                fseek(s_f, 0, SEEK_SET) == 0) {
                /* aberto e medido */
            } else {
                fclose(s_f);
                s_f = NULL;
                tam = -1;
            }
        }
    }
    destrancar();
    return tam;
}

static void fechar_leitura(void) {
    trancar();
    if (s_f) {
        fclose(s_f);
        s_f = NULL;
    }
    destrancar();
}

/* Le um bloco. Devolve os bytes lidos, ou -1 se o cartao saiu — o gancho ja
 * fechou o descritor e avancou a geracao fechada, portanto qualquer das duas
 * guardas apanha. */
static int ler_bloco(size_t quanto) {
    int n = -1;
    trancar();
    if (s_f && aberto_ao_negocio()) n = (int)fread(s_bloco, 1, quanto, s_f);
    destrancar();
    return n;
}

static int abrir_directorio(const char *caminho) {
    int ok = 0;
    trancar();
    if (aberto_ao_negocio()) {
        s_dir = opendir(caminho);
        ok = s_dir != NULL;
    }
    destrancar();
    return ok;
}

static void fechar_directorio(void) {
    trancar();
    if (s_dir) {
        closedir(s_dir);
        s_dir = NULL;
    }
    destrancar();
}

/* ---------------------------------------------------------------------------
 * Sockets
 * ------------------------------------------------------------------------ */

static int enviar_tudo(int s, const char *b, size_t n) {
    while (n > 0) {
        int e = send(s, b, n, 0);
        if (e <= 0) return -1;
        b += e;
        n -= (size_t)e;
    }
    return 0;
}

/*
 * As respostas deste ficheiro sao TODAS de formato fixo e nenhuma leva nome de
 * ficheiro: a maior e o 220 do arranque, com 41 bytes. Os 128 sao folga para
 * quem acrescentar texto, nao um limite disputado.
 *
 * A truncagem silenciosa abaixo contradiz de propria a regra que o `tratar`
 * aplica a serio no n < 0 ("meia resposta e pior do que nenhuma"), e fica assim
 * de proposito: la os formatos vem do ftp_processar e podem levar um caminho do
 * cliente, aqui sao todos conhecidos em tempo de compilacao e o unico modo de
 * chegar a 128 e alguem escrever uma resposta nova longa demais — que se ve na
 * hora, no ecra do cliente, e nao em producao seis meses depois. Quem
 * acrescentar aqui uma resposta com conteudo variavel tem de rever esta decisao.
 */
static void responder(int s, const char *fmt, ...) {
    char b[128];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    if (n <= 0) return;
    if ((size_t)n >= sizeof b) n = (int)sizeof b - 1;
    enviar_tudo(s, b, (size_t)n);
}

static void tempo_limite(int s, int segundos) {
    struct timeval tv = {.tv_sec = segundos, .tv_usec = 0};
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

/*
 * PASV: socket novo por transferencia, porta efemera escolhida pelo lwip. O IP
 * do 227 sai do getsockname do socket de CONTROLO — e o endereco pelo qual o
 * cliente nos alcancou, portanto e o certo por construcao e sem depender de
 * saber quantas interfaces o coletor tem.
 */
static void comando_pasv(int ctrl, int *dados) {
    if (*dados >= 0) { /* PASV repetido sem transferencia pelo meio */
        close(*dados);
        *dados = -1;
    }
    int d = socket(AF_INET, SOCK_STREAM, 0);
    if (d < 0) {
        responder(ctrl, "425 Cannot open data connection\r\n");
        return;
    }
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = 0};
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    struct sockaddr_in loc;
    socklen_t la = sizeof a, ll = sizeof loc;
    if (bind(d, (struct sockaddr *)&a, sizeof a) != 0 || listen(d, 1) != 0 ||
        getsockname(d, (struct sockaddr *)&a, &la) != 0 ||
        getsockname(ctrl, (struct sockaddr *)&loc, &ll) != 0) {
        close(d);
        responder(ctrl, "425 Cannot open data connection\r\n");
        return;
    }
    uint32_t ip = ntohl(loc.sin_addr.s_addr);
    uint16_t p = ntohs(a.sin_port);
    *dados = d;
    responder(ctrl, "227 Entering Passive Mode (%u,%u,%u,%u,%u,%u)\r\n",
              (unsigned)(ip >> 24) & 0xffu, (unsigned)(ip >> 16) & 0xffu,
              (unsigned)(ip >> 8) & 0xffu, (unsigned)ip & 0xffu,
              (unsigned)(p >> 8), (unsigned)(p & 0xffu));
}

static void recusar_extra(void) {
    int c = accept(s_escuta, NULL, NULL);
    if (c < 0) return;
    /* Nao enfileira: uma sessao de cada vez, e quem chega a mais leva a resposta
     * na hora em vez de esperar atras de um cliente que pode estar morto. Nao ha
     * flag de "sessao activa" — estarmos numa sessao ja e o flag. */
    ESP_LOGW(TAG, "segunda ligacao recusada: uma sessao de cada vez");
    responder(c, "421 Too many connections\r\n");
    close(c);
}

/* Drena, SEM bloquear, uma segunda ligacao chegada a meio de uma transferencia.
 * Sem isto o "nao enfileira" so valia entre comandos: durante um RETR ninguem
 * olha para o socket de escuta, e o segundo cliente ficava no backlog do lwip
 * para ser promovido a sessao quando esta acabasse. */
static void drenar_extra(void) {
    fd_set r;
    FD_ZERO(&r);
    FD_SET(s_escuta, &r);
    struct timeval zero = {0, 0};
    if (select(s_escuta + 1, &r, NULL, NULL, &zero) > 0) recusar_extra();
}

/*
 * Nao bloqueante: verdadeiro so se o CONTROLO morreu (FIN ordeiro ou RST),
 * nunca por haver dados a espera nele — o cliente FTP nao manda comando novo
 * a meio de um RETR/LIST, portanto "ha algo para ler" so acontece quando esse
 * algo e o fim da ligacao.
 *
 * Sem isto, um RETR/LIST so nota que o Hub sumiu quando o `send` no socket de
 * DADOS falhar — e se o par continuar a aceitar bytes devagar (Wi-Fi ruim,
 * cliente pendurado) esse `send` nunca falha, a sessao nunca acaba, e o 421
 * aos que chegam a seguir vira permanente em vez de passageiro.
 *
 * Sem `select`, de proposito: poe-se o socket sem-bloqueio SO PARA ESTA
 * CHAMADA e pergunta-se directo por um `recv(MSG_PEEK)` — sem dado nenhum
 * devolve `EWOULDBLOCK` (vivo, silencioso — o normal a meio de um RETR); 0 e
 * FIN; erro a serio (por exemplo `ECONNRESET`) e a queda que se anda a
 * procurar. Mesma forma da pergunta, sem depender de o `select` propagar
 * estado de ligacao morta em vez de so "ha dado novo".
 */
static int ctrl_caiu(int ctrl) {
    int on = 1;
    ioctl(ctrl, FIONBIO, &on);
    char pico;
    int n = recv(ctrl, &pico, 1, MSG_PEEK);
    int falhou = n < 0 && errno != EWOULDBLOCK && errno != EAGAIN;
    int off = 0;
    ioctl(ctrl, FIONBIO, &off);
    return n == 0 || falhou;
}

/*
 * Aceita a ligacao de dados do PASV. Devolve o socket ligado, ou -1.
 *
 * CONSOME SEMPRE o `*dados`: fecha-o e poe-no a -1 em TODOS os caminhos de
 * saida, incluindo os dois returns antecipados e o do prazo esgotado. Um PASV
 * serve uma transferencia e o cliente manda outro antes da seguinte, portanto
 * o socket de escuta do PASV nunca sobrevive a esta chamada.
 *
 * Nao e detalhe interno: e por causa disto que os ramos de erro do
 * comando_listar e do comando_retr fazem `return` sem fechar o `*dados` e
 * mesmo assim nao ha fuga de descritor. Quem mexer no tratamento de erro daqui
 * parte esses dois chamadores em silencio — e uma fuga de descritores so se
 * manifesta no quinto ou sexto pedido do Hub, muito longe da alteracao.
 *
 * Duas coisas acontecem enquanto se espera: continua-se a recusar segundas
 * ligacoes, e confirma-se que quem se ligou aos dados e o MESMO par do socket
 * de controlo. Sem essa confirmacao, qualquer um na LAN que apanhe a porta
 * efemera dentro da janela recebe a listagem — ou o ficheiro — destinados ao
 * Hub autenticado. E a exposicao classica do FTP passivo, e aqui o que sai pela
 * porta e prova regulatoria.
 */
static int aceitar_dados(int ctrl, int *dados) {
    if (*dados < 0) return -1;

    struct sockaddr_in par_ctrl;
    socklen_t lc = sizeof par_ctrl;
    if (getpeername(ctrl, (struct sockaddr *)&par_ctrl, &lc) != 0) {
        close(*dados);
        *dados = -1;
        return -1;
    }

    /*
     * PRAZO ABSOLUTO, calculado uma vez fora do laco. Com o timeout a nascer
     * dentro do laco, cada ligacao recusada — uma segunda sessao, ou um par
     * errado — comprava um ESPERA_DADOS_S inteiro de novo, e um vizinho na LAN
     * prendia a tarefa do ftpd aqui o tempo que quisesse so a reconectar-se,
     * com o Hub sem puxar nada durante esse tempo. Recusar continua a ser de
     * graca; comprar tempo novo e que nao pode.
     *
     * A subtraccao em TickType_t e depois o sinal: assim a conta sobrevive a
     * volta do contador de tiques (~49 dias a 1000 Hz), que uma comparacao
     * directa "agora >= fim" nao sobrevive.
     */
    TickType_t fim = xTaskGetTickCount() + pdMS_TO_TICKS(ESPERA_DADOS_S * 1000);

    int c = -1;
    for (;;) {
        int32_t falta = (int32_t)(fim - xTaskGetTickCount());
        if (falta <= 0) break; /* o cliente nao veio buscar os dados */
        uint32_t ms = (uint32_t)falta * portTICK_PERIOD_MS;

        fd_set r;
        FD_ZERO(&r);
        FD_SET(*dados, &r);
        FD_SET(s_escuta, &r);
        struct timeval tv = {.tv_sec = ms / 1000, .tv_usec = (ms % 1000) * 1000};
        int maior = (*dados > s_escuta ? *dados : s_escuta) + 1;
        int pronto = select(maior, &r, NULL, NULL, &tv);
        if (pronto <= 0) break;
        if (FD_ISSET(s_escuta, &r)) recusar_extra();
        if (!FD_ISSET(*dados, &r)) continue;

        struct sockaddr_in par;
        socklen_t lp = sizeof par;
        c = accept(*dados, (struct sockaddr *)&par, &lp);
        if (c < 0) break;
        if (par.sin_addr.s_addr == par_ctrl.sin_addr.s_addr) break;
        ESP_LOGW(TAG, "ligacao de dados de outro endereco: recusada");
        close(c);
        c = -1;
        /* Nao se desiste: o Hub legitimo pode ainda estar a caminho. */
    }

    close(*dados);
    *dados = -1;
    if (c >= 0) tempo_limite(c, INACTIVIDADE_S);
    return c;
}

/* ---------------------------------------------------------------------------
 * LIST / NLST / RETR / SIZE
 * ------------------------------------------------------------------------ */

/*
 * Formato UNIX, que e o que o ftplib do Python e o hub/coletores_externos.py
 * vao parsear.
 *
 * O ".parcial" aparece na listagem como qualquer outro ficheiro, de proposito:
 * no FTP nao ha metadado nenhum, e e pelo sufixo do nome que o Pi distingue um
 * dia ainda aberto de um dia selado (D5).
 */
/* O snprintf devolve o que QUERIA escrever, nao o que coube: usar isso a seco
 * mandava para o socket o que esta para la do buffer. */
static size_t coube(int escrito) {
    if (escrito < 0) return 0;
    return (size_t)escrito < sizeof s_linha_lst ? (size_t)escrito
                                                : sizeof s_linha_lst - 1;
}

/* Recebe o nome JA COPIADO, e nao o struct dirent: ver o laco do comando_listar.
 * O `dir_dirent` e o palpite do readdir; o stat, quando corre, sabe melhor. */
static size_t formatar_entrada(const char *dir, const char *nome, int dir_dirent,
                               int so_nome) {
    int escrito;
    if (so_nome) {
        escrito = snprintf(s_linha_lst, sizeof s_linha_lst, "%s\r\n", nome);
        return coube(escrito);
    }
    int ehdir = dir_dirent;
    unsigned long tam = 0;
    char data[16] = "Jan 01 00:00";

    struct stat st;
    int n = snprintf(s_caminho, sizeof s_caminho, "%s/%s", dir, nome);
    int tem = 0;
    if (n > 0 && (size_t)n < sizeof s_caminho) {
        trancar();
        tem = s_dir && aberto_ao_negocio() && stat(s_caminho, &st) == 0;
        destrancar();
    }
    if (tem) {
        tam = (unsigned long)st.st_size;
        ehdir = S_ISDIR(st.st_mode);
        struct tm tm;
        if (localtime_r(&st.st_mtime, &tm)) strftime(data, sizeof data, "%b %d %H:%M", &tm);
    }
    /* stat falhado nao apaga a entrada da listagem: um tamanho errado faz o Pi
     * puxar na mesma (e o RETR serve o tamanho verdadeiro), enquanto uma entrada
     * em falta e um dia de prova que ele nunca vai buscar. */

    escrito = snprintf(s_linha_lst, sizeof s_linha_lst,
                       "%crw-r--r-- 1 ftp ftp %10lu %s %s\r\n",
                       ehdir ? 'd' : '-', tam, data, nome);
    return coube(escrito);
}

static void comando_listar(int ctrl, int *dados, const char *caminho, int so_nome) {
    if (*dados < 0) {
        responder(ctrl, "425 Use PASV first\r\n");
        return;
    }
    if (!abrir_directorio(caminho)) {
        close(*dados);
        *dados = -1;
        responder(ctrl, "550 No such directory\r\n");
        return;
    }
    responder(ctrl, "150 Here comes the directory listing\r\n");
    int c = aceitar_dados(ctrl, dados);
    if (c < 0) {
        fechar_directorio();
        responder(ctrl, "425 Cannot open data connection\r\n");
        return;
    }

    int erro = 0;
    for (;;) {
        /* readdir sob a trava, send fora dela: o gancho de desmontagem espera no
         * maximo por uma entrada, e nao por um cliente lento a receber.
         *
         * O nome e o tipo COPIAM-SE aqui dentro. O struct dirent nao e nosso —
         * o vfs FatFs guarda-o dentro do proprio objecto DIR e o closedir do
         * gancho liberta-o. Le-lo depois de largar a trava era ler memoria que
         * pode ter sido devolvida entretanto. */
        char nome[256];
        int ehdir = 0, vivo, tem;
        trancar();
        struct dirent *e = s_dir ? readdir(s_dir) : NULL;
        vivo = s_dir != NULL && aberto_ao_negocio();
        tem = e != NULL;
        if (tem) {
            snprintf(nome, sizeof nome, "%s", e->d_name);
            ehdir = (e->d_type == DT_DIR);
        }
        destrancar();
        if (!vivo) { erro = 1; break; }
        if (!tem) break;
        size_t bytes = formatar_entrada(caminho, nome, ehdir, so_nome);
        if (!bytes) {
            /* A politica deste laco e nao deixar cair entradas em silencio (ver
             * o stat falhado, mais acima): uma entrada em falta e um dia de
             * prova que o Hub nunca vai buscar. Inalcancavel hoje, mas se algum
             * dia o snprintf falhar quero o nome no log e nao um dia a menos. */
            ESP_LOGW(TAG, "entrada omitida da listagem: \"%s\"", nome);
            continue;
        }
        if (enviar_tudo(c, s_linha_lst, bytes) != 0) { erro = 1; break; }
        /* Uma segunda ligacao nao espera pelo fim da listagem. */
        drenar_extra();
        if (ctrl_caiu(ctrl)) { erro = 1; break; }
    }
    close(c);
    fechar_directorio();
    responder(ctrl, erro ? "426 Transfer aborted\r\n" : "226 Directory send OK\r\n");
}

static void comando_retr(int ctrl, int *dados, const char *caminho) {
    if (*dados < 0) {
        responder(ctrl, "425 Use PASV first\r\n");
        return;
    }
    /* fopen PROPRIO. NUNCA o descritor do arquivo.c: ele mantem os dois
     * ficheiros do dia abertos entre linhas e partilhar a posicao de leitura
     * com quem esta a escrever prova era estragar as duas coisas. */
    long tam = abrir_leitura(caminho);
    if (tam < 0) {
        close(*dados);
        *dados = -1;
        responder(ctrl, "550 Cannot open file\r\n");
        return;
    }
    responder(ctrl, "150 Opening data connection (%ld bytes)\r\n", tam);
    int c = aceitar_dados(ctrl, dados);
    if (c < 0) {
        fechar_leitura();
        responder(ctrl, "425 Cannot open data connection\r\n");
        return;
    }

    int erro = 0;
    long restante = tam; /* exactamente o que se anunciou, nem mais nem menos */
    while (restante > 0) {
        /* Leitura dentro da trava (no ler_bloco), send fora dela — a mesma
         * divisao do laco do comando_listar e pela mesma razao: o gancho de
         * desmontagem espera no maximo por um bloco, nunca por um cliente
         * lento a receber. */
        size_t quanto = restante < BLOCO ? (size_t)restante : (size_t)BLOCO;
        int n = ler_bloco(quanto);
        if (n <= 0) { erro = 1; break; } /* n < 0: o cartao saiu entre blocos */
        if (enviar_tudo(c, s_bloco, (size_t)n) != 0) { erro = 1; break; }
        restante -= n;
        /* Um tique por bloco para nao esfomear a coleta, que corre acima desta.
         * A 1000 Hz sao 4 KB/ms de tecto teorico — muito acima do que o SD por
         * SPI atras de um expansor I2C entrega, portanto nao custa debito. */
        vTaskDelay(1);
        /* Um download grande nao pode deixar o proximo cliente pendurado. */
        drenar_extra();
        if (ctrl_caiu(ctrl)) { erro = 1; break; }
    }
    close(c);
    fechar_leitura();
    responder(ctrl, erro ? "426 Transfer aborted\r\n" : "226 Transfer complete\r\n");
}

/*
 * CWD. O ftp_proto ja escreveu o s->cwd optimisticamente e so garante que o
 * caminho e sintacticamente valido e nao foge da raiz — quem confirma que ele
 * EXISTE e este stat. Um CWD que mente da um LIST vazio, e um LIST vazio faz o
 * Hub concluir que nao ha prova para levar.
 */
static void comando_cwd(int ctrl, ftp_sessao_t *s, const char *anterior) {
    struct stat st;
    int existe;
    trancar();
    existe = aberto_ao_negocio() && stat(s->pendente, &st) == 0 && S_ISDIR(st.st_mode);
    destrancar();
    if (existe) {
        responder(ctrl, "250 Directory changed\r\n");
        return;
    }
    /* Repor a copia: o contrato do ftpd_proto.h poe isto a cargo de quem chama. */
    memcpy(s->cwd, anterior, sizeof s->cwd);
    responder(ctrl, "550 No such directory\r\n");
}

static void comando_size(int ctrl, const char *caminho) {
    long tam = abrir_leitura(caminho);
    fechar_leitura();
    if (tam < 0) responder(ctrl, "550 Cannot open file\r\n");
    else responder(ctrl, "213 %ld\r\n", tam);
}

/* ---------------------------------------------------------------------------
 * Sessao
 * ------------------------------------------------------------------------ */

/* O ftp_proto colapsa LIST e NLST na mesma accao (o caminho resolve-se igual),
 * portanto o formato da listagem so se sabe olhando para o verbo da linha crua.
 * E aqui a unica leitura de comando fora do modulo testado, e fica assim em vez
 * de acrescentar um campo a um modulo que ja tem uma suite de host por cima. */
static int e_nlst(const char *linha) {
    static const char v[] = "NLST";
    for (int i = 0; i < 4; i++) {
        char c = linha[i];
        if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
        if (c != v[i]) return 0;
    }
    return linha[4] == '\0' || linha[4] == ' ';
}

/* Trata uma linha ja sem CRLF. Devolve 0 para continuar, -1 para fechar. */
static int tratar(ftp_sessao_t *s, const char *linha, int ctrl, int *dados) {
    /* A copia do cwd ANTES da chamada: o CWD escreve-o optimisticamente e e
     * daqui que ele se repoe se o directorio nao existir (contrato do
     * ftpd_proto.h). E a unica coisa que aquele modulo pede a este. */
    char cwd_antes[FTP_CAMINHO_MAX];
    memcpy(cwd_antes, s->cwd, sizeof cwd_antes);

    char r[FTP_CAMINHO_MAX + 64];
    int n = ftp_processar(s, linha, RAIZ, s_user, s_senha, r, sizeof r);
    /* -1: a resposta nao coube e o modulo deixou-a VAZIA de proposito. Meia
     * resposta e pior do que nenhuma — fecha-se. */
    if (n < 0) return -1;
    /* O `n` e a unica medida da resposta. NUNCA strlen(r): nos caminhos que
     * devolvem 0 bytes o buffer pode ficar por tocar, e um strlen ai mandava
     * pilha desta tarefa para dentro do socket. */
    if (n > 0 && enviar_tudo(ctrl, r, (size_t)n) != 0) return -1;

    switch (s->accao) {
        case FTP_NENHUMA: break;
        case FTP_PASSIVO: comando_pasv(ctrl, dados); break;
        case FTP_LISTAR: comando_listar(ctrl, dados, s->pendente, e_nlst(linha)); break;
        case FTP_ENVIAR: comando_retr(ctrl, dados, s->pendente); break;
        case FTP_TAMANHO: comando_size(ctrl, s->pendente); break;
        case FTP_MUDAR_DIR: comando_cwd(ctrl, s, cwd_antes); break;
        case FTP_FECHAR: return -1; /* o 221 ja saiu acima */
        default:
            /*
             * Accao que o ftpd_proto marcou e este servidor nao trata. Ela vem
             * com ZERO bytes de resposta, portanto sem este ramo o cliente
             * ficava a espera para sempre de uma resposta que ninguem ia
             * escrever — falha em silencio exactamente na costura entre os dois
             * modulos, que e onde ela custa mais a encontrar.
             */
            ESP_LOGE(TAG, "accao %d sem tratamento neste servidor", (int)s->accao);
            responder(ctrl, "502 Command not implemented\r\n");
            break;
    }
    return 0;
}

static void sessao(int ctrl) {
    ftp_sessao_t s;
    ftp_sessao_iniciar(&s);
    tempo_limite(ctrl, INACTIVIDADE_S);
    int dados = -1;

    responder(ctrl, "220 Coletor Sentinela (somente leitura)\r\n");

    /* Uma linha de comando nunca e maior do que um caminho mais o verbo. */
    char buf[FTP_CAMINHO_MAX + 16];
    size_t usado = 0;
    int sair = 0;

    while (!sair) {
        /* O select vigia os dois: o controlo, e o socket de escuta para que uma
         * segunda ligacao leve 421 em vez de apodrecer na fila do lwip. O
         * esgotar do tempo E a inactividade. */
        fd_set r;
        FD_ZERO(&r);
        FD_SET(ctrl, &r);
        FD_SET(s_escuta, &r);
        struct timeval tv = {.tv_sec = INACTIVIDADE_S, .tv_usec = 0};
        int maior = (ctrl > s_escuta ? ctrl : s_escuta) + 1;
        int pronto = select(maior, &r, NULL, NULL, &tv);
        if (pronto < 0) break;
        if (pronto == 0) {
            ESP_LOGW(TAG, "sessao sem actividade ha %d s: fechada", INACTIVIDADE_S);
            break;
        }
        if (FD_ISSET(s_escuta, &r)) recusar_extra();
        if (!FD_ISSET(ctrl, &r)) continue;

        int lidos = recv(ctrl, buf + usado, sizeof buf - 1 - usado, 0);
        if (lidos <= 0) break;
        usado += (size_t)lidos;
        buf[usado] = '\0';

        /* Um recv pode trazer varias linhas, ou meia. */
        for (;;) {
            char *fim = memchr(buf, '\n', usado);
            if (!fim) {
                if (usado == sizeof buf - 1) {
                    /* Linha absurda: descarta-se o pedaco e responde-se, em vez
                     * de crescer o buffer ou ficar preso a espera do '\n'. */
                    usado = 0;
                    responder(ctrl, "500 Line too long\r\n");
                }
                break;
            }
            size_t n = (size_t)(fim - buf);
            size_t resto = usado - n - 1;
            if (n > 0 && buf[n - 1] == '\r') n--;
            char linha[sizeof buf];
            memcpy(linha, buf, n);
            linha[n] = '\0';
            memmove(buf, fim + 1, resto);
            usado = resto;
            buf[usado] = '\0';

            if (tratar(&s, linha, ctrl, &dados) != 0) { sair = 1; break; }
        }
    }

    if (dados >= 0) close(dados);
    close(ctrl);
    /* A marca de agua a seguir ao pico real desta tarefa (FatFs + lwip na mesma
     * cadeia), e nao de x em x segundos: e no fim de uma sessao que ela quer
     * dizer alguma coisa. Mesma medicao que a coleta faz no seu batimento. */
    ESP_LOGI(TAG, "sessao terminada; pilha livre %u B",
             (unsigned)uxTaskGetStackHighWaterMark(NULL));
}

/* ---------------------------------------------------------------------------
 * Tarefa
 * ------------------------------------------------------------------------ */

static void tarefa_ftpd(void *arg) {
    (void)arg;
    for (;;) {
        int c = accept(s_escuta, NULL, NULL);
        if (c < 0) continue;
        sessao(c);
    }
}

/* Abre o socket de escuta. Fica no ftpd_iniciar e nao na tarefa para que uma
 * porta ocupada seja um erro DEVOLVIDO a quem mandou o servidor subir, e nao um
 * ESP_LOGE que passa a correr num contexto que ja ninguem observa. */
static int abrir_escuta(uint16_t porta) {
    int ls = socket(AF_INET, SOCK_STREAM, 0);
    if (ls < 0) {
        ESP_LOGE(TAG, "sem socket para escutar");
        return -1;
    }
    int um = 1;
    setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &um, sizeof um);
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(porta)};
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(ls, (struct sockaddr *)&a, sizeof a) != 0 || listen(ls, 1) != 0) {
        ESP_LOGE(TAG, "porta %u ocupada ou indisponivel", (unsigned)porta);
        close(ls);
        return -1;
    }
    /* Defesa em profundidade: todos os accept deste socket ja estao atras de um
     * select, portanto isto nunca devia disparar. Existe porque se algum dia
     * disparar, o que bloqueia e o servidor INTEIRO e para sempre — a tarefa so
     * tem este laco. O accept a devolver -1 de segundo a segundo custa nada; o
     * laco trata disso com um continue. */
    tempo_limite(ls, 1);
    return ls;
}

int ftpd_iniciar(uint16_t porta, const char *usuario, const char *senha) {
    /* Cinto por cima dos suspensorios: o ftpd_proto ja recusa autenticar com
     * credencial vazia, mas nao arrancar de todo evita ter a porta 21 aberta a
     * anunciar-se. Um FTP sem senha por cima do cartao da prova e pior do que
     * nao haver FTP nenhum. */
    if (!usuario || !senha || !usuario[0] || !senha[0]) {
        ESP_LOGW(TAG, "sem senha no NVS (coletor/ftp_senha): servidor NAO arranca");
        return -1;
    }
    snprintf(s_user, sizeof s_user, "%s", usuario);
    snprintf(s_senha, sizeof s_senha, "%s", senha);

    s_trava = xSemaphoreCreateMutex();
    if (!s_trava) return -2;

    s_escuta = abrir_escuta(porta);
    if (s_escuta < 0) return -2;

    /* ANTES do xTaskCreate, e nao a entrada da tarefa: a lista de ganchos do
     * sd.c nao tem trava nenhuma e quem a percorre corre noutra tarefa. Mesma
     * razao que o coleta.c:723.
     *
     * CHAMAR UMA VEZ. Nao ha como desregistar um gancho, portanto um arranque
     * que falhe no xTaskCreate abaixo gasta para sempre um dos dois slots (e
     * deixa o s_trava alocado). Fica assim de proposito: registar so depois do
     * xTaskCreate arrumava esse caso, mas punha a correccao a depender da ordem
     * do main.c — hoje o ftpd_iniciar corre antes do coleta_iniciar, e e a
     * tarefa da coleta que chama o reavaliar. Trocar uma invariante local, que
     * se le aqui, por uma global que um reordenar do arranque parte em silencio
     * e mau negocio; o caso que isto protege nunca corre, porque o coletor
     * chama isto uma vez e nao tenta outra vez. */
    armazenamento_ao_desmontar(ao_desmontar);

    /*
     * 6144, e agora e um numero MEDIDO — era 8192 herdado da coleta.
     *
     * Bancada 2026-07-31, sessoes reais com LIST e RETR: a marca de agua no fim
     * da sessao deu 5772, 5276, 4668 e 4284 bytes LIVRES dos 8192. O pior caso
     * gastou portanto 3908 bytes, e 6144 deixa ~36% de folga por cima disso —
     * a mesma margem com que a pilha da coleta foi dimensionada.
     *
     * Os 2048 bytes que isto larga NAO sao cosmetica: saem da RAM INTERNA, que
     * e o recurso que se esgotou nesta bancada (heap DMA com 19 bytes de minimo,
     * o driver do cartao sem conseguir alocar um buffer de sector, e o Wi-Fi a
     * cair por arrasto). Ver o batimento da coleta e o TODO.
     *
     * Continua a medir-se sozinha: a linha "pilha livre" sai no fim de CADA
     * sessao. Se algum dia descer abaixo de ~1,5 kB, subir isto outra vez.
     *
     * Prioridade 2: abaixo da coleta (3). Servir ficheiros nunca pode atrasar
     * quem produz a prova.
     */
    if (xTaskCreate(tarefa_ftpd, "ftpd", 6144, NULL, 2, NULL) != pdPASS) {
        ESP_LOGE(TAG, "sem memoria para a tarefa: servidor NAO arranca");
        close(s_escuta);
        s_escuta = -1;
        return -2;
    }
    ESP_LOGI(TAG, "a escutar na porta %u (somente leitura, utilizador \"%s\")",
             (unsigned)porta, s_user);
    return 0;
}
