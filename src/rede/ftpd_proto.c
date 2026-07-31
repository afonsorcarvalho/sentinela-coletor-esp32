/*
 * Protocolo FTP read-only. O porque de existir separado esta no ftpd_proto.h.
 *
 * Sem tabela de despacho e sem callbacks de proposito: sao doze comandos que o
 * design fixa e nunca mais, e um if/else lido de cima a baixo mostra a ordem
 * das guardas — autenticar, so depois tocar no cartao — que uma tabela
 * esconderia.
 */
#include <stdio.h>
#include <string.h>

#include "contrato/formato.h"
#include "rede/ftpd_proto.h"

void ftp_sessao_iniciar(ftp_sessao_t *s) {
    memset(s, 0, sizeof *s);
    s->cwd[0] = '/';
}

/* -------------------------------- caminho -------------------------------- */

int ftp_resolver(const char *raiz, const char *cwd, const char *arg,
                 char *saida, size_t max) {
    if (max == 0) return -1;
    saida[0] = '\0';

    /* O piso comum a todo o texto do projecto: '|', '\n' e '\r'. Aqui o '\n'
     * nao e so feio — injectava uma linha inteira na resposta de controlo ou
     * na listagem, que sao ambas protocolos de linha. */
    if (!formato_identificador_valido(arg)) return -1;
    /* A barra invertida e recusada em bloco em vez de interpretada: o FatFs
     * aceita-a como separador, portanto trata-la como caracter de nome dava
     * uma SEGUNDA gramatica de caminho que este resolvedor nao ve — e e por
     * essa que a fuga sairia. */
    if (strchr(arg, '\\')) return -1;
    /* O ':' pela mesma razao de segunda gramatica: em FAT e separador de
     * VOLUME. O arquivo.c:60 ja documenta esta recusa como delta conhecido em
     * relacao ao contrato/formato.py; nao ficar mais permissivo do que ele
     * seria absurdo ao contrario — o arquivo.c come nomes do Odoo, que e de
     * confianca, e este come de um Hub que pode estar comprometido. */
    if (strchr(arg, ':')) return -1;
    /* A aspa vai pelo mesmo caminho, e pela mesma razao: o 257 do PWD devolve
     * o caminho ENTRE ASPAS, portanto uma aspa embebida fecha a string a meio
     * e o cliente le outra coisa. O RFC 959 resolve-o duplicando-a na
     * resposta; recusa-la a entrada e uma linha em vez de dez e tira o
     * problema em vez de o tratar. Nenhum nome que o coletor gera a leva. */
    if (strchr(arg, '"')) return -1;

    /* Caminho virtual, sem barra final. A raiz e a string VAZIA (nao "/"),
     * para que ".." no fundo do buffer seja simplesmente "n == 0". */
    char v[FTP_CAMINHO_MAX];
    size_t n = 0;
    v[0] = '\0';
    if (arg[0] != '/') { /* relativo: parte do cwd; absoluto parte da raiz */
        n = strlen(cwd);
        if (n >= sizeof v) return -1;
        memcpy(v, cwd, n + 1);
        while (n > 0 && v[n - 1] == '/') v[--n] = '\0';
    }

    for (const char *p = arg; *p;) {
        while (*p == '/') p++;
        const char *ini = p;
        while (*p && *p != '/') p++;
        size_t len = (size_t)(p - ini);
        if (len == 0) continue;                          /* "//" e barra final */
        if (len == 1 && ini[0] == '.') continue;
        if (len == 2 && ini[0] == '.' && ini[1] == '.') {
            if (n == 0) return -1;                       /* fuga acima da raiz */
            while (n > 0 && v[n - 1] != '/') n--;
            if (n > 0) n--;                              /* come a barra */
            v[n] = '\0';
            continue;
        }
        if (n + 1 + len >= sizeof v) return -1;
        v[n++] = '/';
        memcpy(v + n, ini, len);
        n += len;
        v[n] = '\0';
    }
    if (n == 0) { v[0] = '/'; v[1] = '\0'; n = 1; }      /* a propria raiz */

    size_t lr = strlen(raiz);
    if (lr + n >= max) return -1;                        /* nao truncar */
    memcpy(saida, raiz, lr);
    memcpy(saida + lr, v, n + 1);
    return 0;
}

/* -------------------------------- comandos ------------------------------- */

static int resp(char *r, size_t max, const char *texto) {
    if (max == 0) return -1;
    int n = snprintf(r, max, "%s\r\n", texto);
    if (n < 0 || (size_t)n >= max) { r[0] = '\0'; return -1; }
    return n;
}

/* Comparacao de senha em tempo constante: nao vaza o prefixo certo a quem so
 * consegue medir respostas. (O canal e em claro; isto nao o compensa.) */
static int igual_ct(const char *a, const char *b) {
    size_t la = strlen(a), lb = strlen(b);
    unsigned d = (la != lb) ? 1u : 0u;
    for (size_t i = 0; i < la; i++) {
        unsigned char c = lb ? (unsigned char)b[i % lb] : 0u;
        d |= (unsigned)((unsigned char)a[i] ^ c);
    }
    return d == 0;
}

/* A mao em vez do toupper(): passar um `char` negativo ao toupper e UB, e a
 * linha vem da rede em bytes que podem ter o bit alto. Nao "simplificar". */
static char maiuscula(char c) {
    return (c >= 'a' && c <= 'z') ? (char)(c - 'a' + 'A') : c;
}

/* Resolve o argumento de um comando que toca no cartao para `s->pendente` e
 * marca a accao. Argumento vazio (LIST/NLST sem nada) significa o cwd. */
static int pedir(ftp_sessao_t *s, const char *raiz, const char *arg,
                 ftp_accao_t accao, char *r, size_t max) {
    if (ftp_resolver(raiz, s->cwd, arg[0] ? arg : ".",
                     s->pendente, sizeof s->pendente) != 0) {
        s->pendente[0] = '\0';
        return resp(r, max, "550 Permission denied");
    }
    s->accao = accao;
    return 0; /* a resposta depende do cartao/socket: e do ftpd.c */
}

int ftp_processar(ftp_sessao_t *s, const char *linha, const char *raiz,
                  const char *utilizador, const char *senha,
                  char *resposta, size_t max) {
    s->accao = FTP_NENHUMA;
    /* Nunca deixar a `resposta` por tocar. Os caminhos que devolvem 0 nao
     * escrevem nada, e um chamador que se enganasse a usar strlen() em vez do
     * valor devolvido mandava lixo da pilha para a rede. Ver o header. */
    if (max) resposta[0] = '\0';

    char verbo[8];
    size_t i = 0;
    while (linha[i] && linha[i] != ' ' && i < sizeof verbo - 1) {
        verbo[i] = maiuscula(linha[i]);
        i++;
    }
    verbo[i] = '\0';
    /* Verbo maior do que qualquer um dos nossos: desconhecido, e o buffer nao
     * transborda porque a copia parou sozinha. */
    if (linha[i] && linha[i] != ' ') return resp(resposta, max, "500 Unknown command");
    const char *arg = (linha[i] == ' ') ? linha + i + 1 : "";

    if (strcmp(verbo, "USER") == 0) {
        /* Responde-se 331 mesmo a um nome errado: dizer "esse utilizador nao
         * existe" so ajudava quem esta a adivinhar. O erro sai todo no PASS. */
        s->estado = (strcmp(arg, utilizador) == 0) ? FTP_USER_DADO : FTP_ANON;
        return resp(resposta, max, "331 Password required");
    }
    if (strcmp(verbo, "PASS") == 0) {
        /* Credencial por preencher nao autentica NINGUEM, nem com um PASS
         * vazio a acertar-lhe. Antes do provisionamento (a tela e o Odoo so
         * chegam nas tasks seguintes) o utilizador e a senha sao "" — sem esta
         * guarda, o primeiro coletor que arrancasse com o servidor ligado
         * dava o cartao inteiro a quem estivesse na mesma rede. A guarda fica
         * aqui, e nao no ftpd.c, porque aqui e por onde todos os chamadores
         * passam. */
        if (!utilizador[0] || !senha[0]) {
            s->estado = FTP_ANON;
            return resp(resposta, max, "530 Login incorrect");
        }
        if (s->estado == FTP_USER_DADO && igual_ct(arg, senha)) {
            s->estado = FTP_AUTENTICADO;
            return resp(resposta, max, "230 User logged in");
        }
        s->estado = FTP_ANON; /* falhar volta ao inicio: exige USER de novo */
        return resp(resposta, max, "530 Login incorrect");
    }
    if (strcmp(verbo, "QUIT") == 0) {
        s->accao = FTP_FECHAR;
        return resp(resposta, max, "221 Goodbye");
    }
    if (s->estado != FTP_AUTENTICADO) {
        return resp(resposta, max, "530 Please login with USER and PASS");
    }

    if (strcmp(verbo, "SYST") == 0) return resp(resposta, max, "215 UNIX Type: L8");
    if (strcmp(verbo, "TYPE") == 0) {
        /* 'A' entra tao aceite como 'I' porque o ftplib.retrlines() manda
         * TYPE A antes de LIST, e o cliente do Pi vai ser ftplib (o
         * hub/coletores_externos.py ainda esta por escrever, no repo
         * odoo_sentinela). Enviamos bytes crus nos dois casos. */
        char t = maiuscula(arg[0]);
        if ((t == 'I' || t == 'A') && (arg[1] == '\0' || arg[1] == ' ')) {
            return resp(resposta, max, "200 Type set");
        }
        return resp(resposta, max, "504 Type not supported");
    }
    if (strcmp(verbo, "PWD") == 0) {
        /* Sem duplicar aspas: o ftp_resolver ja nao deixa entrar nenhuma, e o
         * cwd so vem de la. */
        char linha_resp[FTP_CAMINHO_MAX + 32];
        snprintf(linha_resp, sizeof linha_resp, "257 \"%s\"", s->cwd);
        return resp(resposta, max, linha_resp);
    }
    if (strcmp(verbo, "CWD") == 0) {
        /* Sem argumento e erro de sintaxe, nao "fica onde estas": um 250 a um
         * CWD vazio dizia ao cliente que a mudanca aconteceu. */
        if (!arg[0]) return resp(resposta, max, "501 Syntax error in parameters");
        /* Resolve-se DUAS vezes o mesmo argumento porque as duas formas sao
         * precisas e sao diferentes: a virtual para o cwd, a real para o
         * pendente. Chamar a mesma funcao pura outra vez e mais barato de ler
         * do que um segundo sitio a colar a raiz a um caminho.
         *
         * Raiz VAZIA: o cwd guarda-se virtual. Buffer a parte para que um
         * caminho recusado nao deixe o cwd a meio. */
        char novo[FTP_CAMINHO_MAX];
        if (ftp_resolver("", s->cwd, arg, novo, sizeof novo) != 0) {
            return resp(resposta, max, "550 Permission denied");
        }
        /* O caminho REAL vai no pendente pela mesma porta que o RETR usa; e o
         * ftpd.c que faz stat e responde 250 ou 550. Aqui nao se sabe o que
         * existe no cartao, e um CWD que mente da um LIST vazio — que o Hub le
         * como "nao ha prova para levar". */
        int n = pedir(s, raiz, arg, FTP_MUDAR_DIR, resposta, max);
        if (n == 0) strcpy(s->cwd, novo); /* optimista; ver o contrato no header */
        return n;
    }
    if (strcmp(verbo, "PASV") == 0) {
        s->accao = FTP_PASSIVO;
        return 0; /* o 227 leva IP e porta, que so o ftpd.c sabe */
    }
    if (strcmp(verbo, "LIST") == 0 || strcmp(verbo, "NLST") == 0) {
        return pedir(s, raiz, arg, FTP_LISTAR, resposta, max);
    }
    if (strcmp(verbo, "RETR") == 0) {
        return pedir(s, raiz, arg, FTP_ENVIAR, resposta, max);
    }
    if (strcmp(verbo, "SIZE") == 0) {
        return pedir(s, raiz, arg, FTP_TAMANHO, resposta, max);
    }
    /*
     * READ-ONLY (D3). Estes sete nao sao "por implementar" — sao recusados por
     * decisao, e autenticado nao muda nada. O cartao guarda prova assinada e um
     * Hub comprometido nao lhe pode tocar. Quem vier acrescentar um destes
     * parte o test_comandos_de_escrita_sao_recusados_mesmo_autenticado, que
     * existe exactamente para isso.
     */
    if (strcmp(verbo, "STOR") == 0 || strcmp(verbo, "DELE") == 0 ||
        strcmp(verbo, "RNFR") == 0 || strcmp(verbo, "RNTO") == 0 ||
        strcmp(verbo, "MKD") == 0  || strcmp(verbo, "RMD") == 0  ||
        strcmp(verbo, "APPE") == 0) {
        return resp(resposta, max, "550 Permission denied");
    }
    /* Passivo apenas: com PORT era o coletor a ligar-se para fora. */
    if (strcmp(verbo, "PORT") == 0) return resp(resposta, max, "502 Command not implemented");

    return resp(resposta, max, "500 Unknown command");
}
