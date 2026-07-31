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
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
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
/* Ritmo do accept em vazio. Nao e por causa das ligacoes — e o unico sitio onde
 * o s_fechado se pode limpar em seguranca (ver "estado partilhado"). Tem de ser
 * bem mais curto do que os 5 s da sonda do sd.c, que e o tempo minimo que o
 * cartao passa desmontado, senao a reinsercao podia passar-nos ao lado. */
#define TICK_ACCEPT_S 1

static char s_user[33];
static char s_senha[65];
static uint16_t s_porta;

/* ---------------------------------------------------------------------------
 * Estado partilhado com o gancho de desmontagem — o contrato do sd.h
 *
 * A trava e so sobre ESTE estado. O barramento ja esta serializado por dentro
 * (transaccao_com_cs) e o FatFs do IDF e reentrante, portanto ler enquanto a
 * coleta escreve nao precisa de trava nenhuma.
 *
 * O s_fechado e a peca que carrega o peso. O armazenamento_montado() e uma
 * FOTOGRAFIA: entre o 1 que devolve e o fopen da linha seguinte o cartao pode
 * ja ter sido desmontado. Por isso:
 *
 *   - o gancho poe s_fechado = 1 e larga o que estiver aberto, SOB ESTA TRAVA;
 *   - toda a ABERTURA (fopen, opendir) corre SOB ESTA MESMA TRAVA e recusa se
 *     s_fechado estiver posto.
 *
 * Isso fecha a janela dos dois lados: ou o gancho chega primeiro e a abertura
 * seguinte falha, ou a abertura chega primeiro e o gancho espera por ela — e
 * espera e o que se quer, porque desmontar por cima de um descritor aberto e
 * que nao pode.
 *
 * Quem limpa o s_fechado e o tique do accept, e SO depois de ver o
 * armazenamento_montado() a ZERO. Esse zero e o instante em que o unmount ja se
 * consumou (o sd.c escreve montado = 0 depois do esp_vfs_fat_sdcard_unmount);
 * limpar o flag mal o cartao volte, sem ter visto o zero, reabria exactamente a
 * janela que ele existe para fechar. Enquanto uma sessao decorre o tique nao
 * corre: um cartao que sai e volta a meio de uma sessao da 550/426 ate a sessao
 * acabar, o que e a resposta certa — quem esta a puxar prova de um cartao que
 * saltou tem de saber que saltou.
 * ------------------------------------------------------------------------ */
static SemaphoreHandle_t s_trava;
static FILE *s_f;   /* ficheiro em transferencia */
static DIR *s_dir;  /* directorio em listagem */
static int s_fechado;

static void trancar(void) { xSemaphoreTake(s_trava, portMAX_DELAY); }
static void destrancar(void) { xSemaphoreGive(s_trava); }

static void ao_desmontar(void) {
    trancar();
    s_fechado = 1;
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
    /* O montado() e so o atalho barato para o caso comum "nao ha cartao"; quem
     * carrega o peso e o s_fechado, e e por isso que o fopen fica aqui dentro. */
    if (!s_fechado && armazenamento_montado()) {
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
 * fechou o descritor e pos o s_fechado, portanto basta ver o s_f a NULL. */
static int ler_bloco(size_t quanto) {
    int n = -1;
    trancar();
    if (s_f && !s_fechado) n = (int)fread(s_bloco, 1, quanto, s_f);
    destrancar();
    return n;
}

static int abrir_directorio(const char *caminho) {
    int ok = 0;
    trancar();
    if (!s_fechado && armazenamento_montado()) {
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

/* Todas as respostas de controlo deste ficheiro cabem folgadamente em 128 (a
 * maior e o 150 com o nome truncado pelo proprio snprintf). */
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

/* Aceita a ligacao de dados e larga o socket de escuta: um PASV serve uma
 * transferencia, e o cliente manda outro antes da seguinte. */
static int aceitar_dados(int *dados) {
    if (*dados < 0) return -1;
    tempo_limite(*dados, ESPERA_DADOS_S);
    int c = accept(*dados, NULL, NULL);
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

static size_t formatar_entrada(const char *dir, const struct dirent *e, int so_nome) {
    int escrito;
    if (so_nome) {
        escrito = snprintf(s_linha_lst, sizeof s_linha_lst, "%s\r\n", e->d_name);
        return coube(escrito);
    }
    int ehdir = (e->d_type == DT_DIR);
    unsigned long tam = 0;
    char data[16] = "Jan 01 00:00";

    struct stat st;
    int n = snprintf(s_caminho, sizeof s_caminho, "%s/%s", dir, e->d_name);
    int tem = 0;
    if (n > 0 && (size_t)n < sizeof s_caminho) {
        trancar();
        tem = !s_fechado && s_dir && stat(s_caminho, &st) == 0;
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
                       ehdir ? 'd' : '-', tam, data, e->d_name);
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
    int c = aceitar_dados(dados);
    if (c < 0) {
        fechar_directorio();
        responder(ctrl, "425 Cannot open data connection\r\n");
        return;
    }

    int erro = 0;
    for (;;) {
        /* readdir sob a trava, send fora dela: o gancho de desmontagem espera no
         * maximo por uma entrada, e nao por um cliente lento a receber. */
        struct dirent *e;
        trancar();
        e = s_dir ? readdir(s_dir) : NULL;
        int vivo = s_dir != NULL && !s_fechado;
        destrancar();
        if (!vivo) { erro = 1; break; }
        if (!e) break;
        size_t bytes = formatar_entrada(caminho, e, so_nome);
        if (bytes && enviar_tudo(c, s_linha_lst, bytes) != 0) { erro = 1; break; }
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
    int c = aceitar_dados(dados);
    if (c < 0) {
        fechar_leitura();
        responder(ctrl, "425 Cannot open data connection\r\n");
        return;
    }

    int erro = 0;
    long restante = tam; /* exactamente o que se anunciou, nem mais nem menos */
    while (restante > 0) {
        size_t quanto = restante < BLOCO ? (size_t)restante : (size_t)BLOCO;
        int n = ler_bloco(quanto);
        if (n <= 0) { erro = 1; break; } /* n < 0: o cartao saiu entre blocos */
        if (enviar_tudo(c, s_bloco, (size_t)n) != 0) { erro = 1; break; }
        restante -= n;
        /* Um tique por bloco para nao esfomear a coleta, que corre acima desta.
         * A 1000 Hz sao 4 KB/ms de tecto teorico — muito acima do que o SD por
         * SPI atras de um expansor I2C entrega, portanto nao custa debito. */
        vTaskDelay(1);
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
    existe = !s_fechado && armazenamento_montado() && stat(s->pendente, &st) == 0 &&
             S_ISDIR(st.st_mode);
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
 * de acrescentar um campo a um modulo que ja tem 43 testes por cima. */
static int e_nlst(const char *linha) {
    static const char v[] = "NLST";
    for (int i = 0; i < 4; i++) {
        char c = linha[i];
        if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
        if (c != v[i]) return 0;
    }
    return linha[4] == '\0' || linha[4] == ' ';
}

static void recusar_extra(int ls) {
    int c = accept(ls, NULL, NULL);
    if (c < 0) return;
    /* Nao enfileira: uma sessao de cada vez, e quem chega a mais leva a resposta
     * na hora em vez de esperar atras de um cliente que pode estar morto. Nao ha
     * flag de "sessao activa" — estarmos dentro desta funcao ja e o flag. */
    ESP_LOGW(TAG, "segunda ligacao recusada: uma sessao de cada vez");
    responder(c, "421 Too many connections\r\n");
    close(c);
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

static void sessao(int ctrl, int ls) {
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
        FD_SET(ls, &r);
        struct timeval tv = {.tv_sec = INACTIVIDADE_S, .tv_usec = 0};
        int maior = (ctrl > ls ? ctrl : ls) + 1;
        int pronto = select(maior, &r, NULL, NULL, &tv);
        if (pronto < 0) break;
        if (pronto == 0) {
            ESP_LOGW(TAG, "sessao sem actividade ha %d s: fechada", INACTIVIDADE_S);
            break;
        }
        if (FD_ISSET(ls, &r)) recusar_extra(ls);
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

    int ls = socket(AF_INET, SOCK_STREAM, 0);
    if (ls < 0) {
        ESP_LOGE(TAG, "sem socket: servidor nao sobe");
        vTaskDelete(NULL);
        return;
    }
    int um = 1;
    setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &um, sizeof um);
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(s_porta)};
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(ls, (struct sockaddr *)&a, sizeof a) != 0 || listen(ls, 1) != 0) {
        ESP_LOGE(TAG, "porta %u ocupada ou indisponivel", (unsigned)s_porta);
        close(ls);
        vTaskDelete(NULL);
        return;
    }
    /* O accept desiste de segundo a segundo para o tique correr. */
    struct timeval tv = {.tv_sec = TICK_ACCEPT_S, .tv_usec = 0};
    setsockopt(ls, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);

    ESP_LOGI(TAG, "a escutar na porta %u (somente leitura, utilizador \"%s\")",
             (unsigned)s_porta, s_user);

    for (;;) {
        /* Ver "estado partilhado": o zero do montado() e a prova de que o
         * unmount se consumou, e so depois dele e seguro voltar a abrir. */
        if (s_fechado && !armazenamento_montado()) {
            trancar();
            s_fechado = 0;
            destrancar();
            ESP_LOGI(TAG, "cartao desmontado; volta a servir quando ele voltar");
        }
        int c = accept(ls, NULL, NULL);
        if (c < 0) continue; /* tempo esgotado: so o tique */
        sessao(c, ls);
    }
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
    s_porta = porta;

    s_trava = xSemaphoreCreateMutex();
    if (!s_trava) return -2;

    /* ANTES do xTaskCreate, e nao a entrada da tarefa: a lista de ganchos do
     * sd.c nao tem trava nenhuma e quem a percorre corre noutra tarefa. Mesma
     * razao que o coleta.c:723. */
    armazenamento_ao_desmontar(ao_desmontar);

    /* 8192 como a coleta, e pela mesma razao dela: esta pilha desce ao FatFs e
     * ao SPI. NAO e um numero medido para ESTA tarefa — mede-se na bancada pela
     * linha "pilha livre" que a sessao imprime no fim, e corrige-se ai.
     *
     * Prioridade 2: abaixo da coleta (3). Servir ficheiros nunca pode atrasar
     * quem produz a prova. */
    xTaskCreate(tarefa_ftpd, "ftpd", 8192, NULL, 2, NULL);
    return 0;
}
