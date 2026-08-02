/*
 * Protocolo FTP — a fronteira de confianca, no host.
 *
 * Uma linha de texto que veio da rede vira um caminho no cartao. E o unico
 * sitio do servidor onde isso acontece, e por isso e o unico que precisa de
 * testes: o resto do ftpd.c e sockets. Tres coisas se provam aqui:
 *
 *  1. Que nada acontece antes de autenticar. Nao basta testar o caso bom do
 *     USER/PASS — cada comando que toca no cartao tem o seu proprio caso a
 *     provar que responde 530 com a sessao por autenticar.
 *
 *  2. Que os SETE comandos de escrita respondem 550 mesmo AUTENTICADO. E o
 *     teste que falha no dia em que alguem acrescentar o STOR "so para
 *     testar". Read-only nao e uma omissao, e o D3: um Hub comprometido nao
 *     pode corromper prova ja assinada.
 *
 *  3. Que nenhum argumento sai da raiz. A chave privada nao esta la (vive no
 *     NVS, assinador.c:51), portanto um `..` que passe nao a entrega — mas da
 *     o cartao inteiro, que e onde esta a prova assinada de todos os dias.
 */
#include <stdio.h>
#include <string.h>
#include <unity.h>

#include "rede/ftpd_proto.h"

#define RAIZ "/sdcard"
#define UTILIZADOR "coletor"
#define SENHA "s3nh4-boa"

static ftp_sessao_t s;
static char r[128];

void setUp(void) {
    ftp_sessao_iniciar(&s);
    memset(r, 0, sizeof r);
}

void tearDown(void) {}

static int cmd(const char *linha) {
    return ftp_processar(&s, linha, RAIZ, UTILIZADOR, SENHA, r, sizeof r);
}

/* Poe a sessao autenticada sem depender do que os testes de login provam. */
static void autenticar(void) {
    cmd("USER " UTILIZADOR);
    cmd("PASS " SENHA);
    TEST_ASSERT_EQUAL_INT(FTP_AUTENTICADO, s.estado);
}

/* O codigo de resposta sao os tres primeiros bytes; o texto que vem a seguir
 * nao e contrato nenhum (o RFC 959 deixa-o livre) e travar os testes nele so
 * dava falsos vermelhos. Onde o texto E pedido pela task, compara-se inteiro. */
static void assert_codigo(const char *esperado) {
    TEST_ASSERT_EQUAL_STRING_LEN(esperado, r, 3);
}

/* --- login ---------------------------------------------------------------- */

void test_user_e_pass_certos_autenticam(void) {
    TEST_ASSERT_GREATER_THAN_INT(0, cmd("USER " UTILIZADOR));
    assert_codigo("331");
    TEST_ASSERT_GREATER_THAN_INT(0, cmd("PASS " SENHA));
    assert_codigo("230");
    TEST_ASSERT_EQUAL_INT(FTP_AUTENTICADO, s.estado);
}

void test_senha_errada_e_recusada(void) {
    cmd("USER " UTILIZADOR);
    cmd("PASS errada");
    assert_codigo("530");
    TEST_ASSERT_EQUAL_INT(FTP_ANON, s.estado);
}

/* Uma senha que e prefixo da boa nao pode passar: e o erro classico de quem
 * compara com strncmp do comprimento do que recebeu. */
void test_senha_que_e_prefixo_da_boa_e_recusada(void) {
    cmd("USER " UTILIZADOR);
    cmd("PASS s3nh4");
    assert_codigo("530");
    TEST_ASSERT_EQUAL_INT(FTP_ANON, s.estado);
}

void test_utilizador_errado_e_recusado_na_senha(void) {
    cmd("USER intruso");
    assert_codigo("331"); /* nao se diz quais os nomes que existem */
    cmd("PASS " SENHA);
    assert_codigo("530");
    TEST_ASSERT_EQUAL_INT(FTP_ANON, s.estado);
}

void test_pass_sem_user_e_recusado(void) {
    cmd("PASS " SENHA);
    assert_codigo("530");
    TEST_ASSERT_EQUAL_INT(FTP_ANON, s.estado);
}

/* Depois de falhar volta-se ao inicio: um PASS a seguir a um PASS falhado tem
 * de exigir USER outra vez, senao a sessao ficava a aceitar tentativas. */
void test_segunda_tentativa_de_senha_exige_user_de_novo(void) {
    cmd("USER " UTILIZADOR);
    cmd("PASS errada");
    cmd("PASS " SENHA);
    assert_codigo("530");
    TEST_ASSERT_EQUAL_INT(FTP_ANON, s.estado);
}

/*
 * Coletor por provisionar: a credencial so chega pela tela ou pelo Odoo nas
 * tasks seguintes, portanto ate la e "". Sem esta guarda um PASS vazio batia
 * certo com a senha vazia e o cartao inteiro ficava aberto a rede local.
 */
void test_credencial_por_preencher_nao_autentica_ninguem(void) {
    ftp_sessao_iniciar(&s);
    ftp_processar(&s, "USER ", RAIZ, "", "", r, sizeof r);
    ftp_processar(&s, "PASS ", RAIZ, "", "", r, sizeof r);
    assert_codigo("530");
    TEST_ASSERT_EQUAL_INT(FTP_ANON, s.estado);

    ftp_sessao_iniciar(&s);
    ftp_processar(&s, "USER", RAIZ, "", "", r, sizeof r);
    ftp_processar(&s, "PASS", RAIZ, "", "", r, sizeof r);
    assert_codigo("530");
    TEST_ASSERT_EQUAL_INT(FTP_ANON, s.estado);
}

/* --- nada acontece antes de autenticar ------------------------------------ */

void test_comandos_antes_de_autenticar_sao_recusados(void) {
    const char *linhas[] = {"LIST", "NLST", "RETR x.txt", "SIZE x.txt",
                            "PWD",  "CWD /", "PASV",      "SYST",
                            "TYPE I"};
    for (size_t i = 0; i < sizeof linhas / sizeof linhas[0]; i++) {
        ftp_sessao_iniciar(&s);
        cmd(linhas[i]);
        TEST_ASSERT_EQUAL_STRING_LEN_MESSAGE("530", r, 3, linhas[i]);
        TEST_ASSERT_EQUAL_INT_MESSAGE(FTP_NENHUMA, s.accao, linhas[i]);
    }
}

/* --- read-only (D3) ------------------------------------------------------- */

void test_comandos_de_escrita_sao_recusados_mesmo_autenticado(void) {
    const char *linhas[] = {"STOR x.txt",  "DELE x.txt", "RNFR x.txt",
                            "RNTO y.txt",  "MKD sub",    "RMD sub",
                            "APPE x.txt"};
    for (size_t i = 0; i < sizeof linhas / sizeof linhas[0]; i++) {
        ftp_sessao_iniciar(&s);
        autenticar();
        cmd(linhas[i]);
        TEST_ASSERT_EQUAL_STRING_MESSAGE("550 Permission denied\r\n", r, linhas[i]);
        TEST_ASSERT_EQUAL_INT_MESSAGE(FTP_NENHUMA, s.accao, linhas[i]);
    }
}

/* --- comandos simples ----------------------------------------------------- */

void test_port_nao_e_suportado(void) {
    autenticar();
    cmd("PORT 10,0,0,1,4,1");
    assert_codigo("502");
    TEST_ASSERT_EQUAL_INT(FTP_NENHUMA, s.accao);
}

void test_syst_responde_unix_l8(void) {
    autenticar();
    cmd("SYST");
    TEST_ASSERT_EQUAL_STRING("215 UNIX Type: L8\r\n", r);
}

void test_type_i_e_aceite(void) {
    autenticar();
    cmd("TYPE I");
    assert_codigo("200");
}

/* O ftplib.retrlines() (que e o que o hub/coletores_externos.py usa para o
 * LIST) manda TYPE A antes de listar. Recusar aqui partia a listagem inteira. */
void test_type_a_e_aceite(void) {
    autenticar();
    cmd("TYPE A");
    assert_codigo("200");
}

void test_type_desconhecido_e_recusado(void) {
    autenticar();
    cmd("TYPE E");
    assert_codigo("504");
}

void test_quit_fecha(void) {
    autenticar();
    cmd("QUIT");
    assert_codigo("221");
    TEST_ASSERT_EQUAL_INT(FTP_FECHAR, s.accao);
}

void test_comando_desconhecido(void) {
    autenticar();
    cmd("BANANAS");
    assert_codigo("500");
}

/*
 * O verbo copia-se para um buffer de 8, e um verbo maior tem de parar a copia.
 * Pelo codigo de resposta isto nao se ve — um verbo lixado da 500 de qualquer
 * maneira — portanto assere-se o ESTADO, que e o que uma copia a mais estraga.
 *
 * Mesmo assim nao chegava: `verbo` vive na pilha do ftp_processar e o `s` na
 * do teste, portanto o estrago fica na moldura de la. Quem apanha isto e o
 * -fsanitize=address do env:native — com ele ligado, tirar o limite ao laco
 * aborta aqui com stack-buffer-overflow em vez de passar. Foi esta prova que
 * o pos no platformio.ini.
 */
void test_verbo_longo_nao_corrompe_a_sessao(void) {
    autenticar();
    cmd("ABCDEFGHIJKLMNOP argumento");
    assert_codigo("500");
    TEST_ASSERT_EQUAL_INT(FTP_AUTENTICADO, s.estado);
    TEST_ASSERT_EQUAL_INT(FTP_NENHUMA, s.accao);
    TEST_ASSERT_EQUAL_STRING("/", s.cwd);
    /* E continua a servir: o comando seguinte responde como sempre. */
    cmd("SYST");
    TEST_ASSERT_EQUAL_STRING("215 UNIX Type: L8\r\n", r);
}

void test_comando_e_insensivel_a_maiusculas(void) {
    autenticar();
    cmd("syst");
    TEST_ASSERT_EQUAL_STRING("215 UNIX Type: L8\r\n", r);
}

/* --- accoes que o chamador tem de completar ------------------------------- */

/*
 * O 227 do PASV leva IP e porta, o 150/226 do RETR so se sabe depois de abrir
 * o ficheiro, e o 213 do SIZE leva o tamanho. Nada disso e conhecido aqui, e
 * inventar meia resposta era pior: estes devolvem ZERO bytes e a `accao` diz
 * ao ftpd.c o que fazer. So o 550 do caminho e que sai daqui — e o unico que
 * este modulo sabe decidir sozinho.
 */
void test_pasv_deixa_a_resposta_ao_chamador(void) {
    autenticar();
    TEST_ASSERT_EQUAL_INT(0, cmd("PASV"));
    TEST_ASSERT_EQUAL_INT(FTP_PASSIVO, s.accao);
}

/*
 * Devolver 0 nao pode deixar a `resposta` por tocar. O ftpd.c deve usar o
 * valor devolvido, mas se se enganar e fizer send(resposta, strlen(resposta))
 * o que ia para a rede era a pilha — e a pilha desta tarefa tem a senha. Cada
 * caminho de zero bytes tem de deixar a resposta VAZIA.
 */
void test_zero_bytes_deixa_a_resposta_vazia(void) {
    const char *linhas[] = {"PASV", "LIST", "NLST", "RETR x.txt",
                            "SIZE x.txt", "CWD sub"};
    for (size_t i = 0; i < sizeof linhas / sizeof linhas[0]; i++) {
        ftp_sessao_iniciar(&s);
        autenticar();
        memset(r, 'Z', sizeof r); /* lixo, como estaria na pilha do chamador */
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, cmd(linhas[i]), linhas[i]);
        TEST_ASSERT_EQUAL_STRING_MESSAGE("", r, linhas[i]);
    }
}

void test_retr_resolve_o_caminho_e_pede_envio(void) {
    autenticar();
    TEST_ASSERT_EQUAL_INT(0, cmd("RETR arquivo.txt"));
    TEST_ASSERT_EQUAL_INT(FTP_ENVIAR, s.accao);
    TEST_ASSERT_EQUAL_STRING(RAIZ "/arquivo.txt", s.pendente);
}

void test_size_pede_tamanho(void) {
    autenticar();
    TEST_ASSERT_EQUAL_INT(0, cmd("SIZE arquivo.txt"));
    TEST_ASSERT_EQUAL_INT(FTP_TAMANHO, s.accao);
    TEST_ASSERT_EQUAL_STRING(RAIZ "/arquivo.txt", s.pendente);
}

void test_nlst_pede_listagem(void) {
    autenticar();
    TEST_ASSERT_EQUAL_INT(0, cmd("NLST"));
    TEST_ASSERT_EQUAL_INT(FTP_LISTAR, s.accao);
}

void test_list_sem_argumento_lista_o_cwd(void) {
    autenticar();
    cmd("CWD /sub");
    TEST_ASSERT_EQUAL_INT(0, cmd("LIST"));
    TEST_ASSERT_EQUAL_INT(FTP_LISTAR, s.accao);
    TEST_ASSERT_EQUAL_STRING(RAIZ "/sub", s.pendente);
}

/* O verbo e insensivel a maiusculas, o ARGUMENTO nao: o FatFs guarda o nome
 * como veio e "X.TXT" nao e o mesmo ficheiro que "x.txt". */
void test_argumento_e_sensivel_a_maiusculas(void) {
    autenticar();
    cmd("retr X.TXT");
    TEST_ASSERT_EQUAL_INT(FTP_ENVIAR, s.accao);
    TEST_ASSERT_EQUAL_STRING(RAIZ "/X.TXT", s.pendente);
}

void test_retr_para_fora_da_raiz_e_recusado(void) {
    autenticar();
    cmd("RETR ../../etc/passwd");
    assert_codigo("550");
    TEST_ASSERT_EQUAL_INT(FTP_NENHUMA, s.accao);
}

/* --- cwd e pwd ------------------------------------------------------------ */

void test_pwd_comeca_na_raiz(void) {
    autenticar();
    cmd("PWD");
    assert_codigo("257");
    TEST_ASSERT_NOT_NULL(strstr(r, "\"/\""));
}

/*
 * O 250 nao sai daqui: um caminho pode ser sintacticamente valido e nao
 * existir no cartao, e um CWD que mente da um LIST vazio — que o Hub le como
 * "nao ha prova para levar". Sai a accao e o caminho REAL para o ftpd.c fazer
 * stat e decidir entre 250 e 550.
 */
void test_cwd_valido_pede_confirmacao_ao_chamador(void) {
    autenticar();
    TEST_ASSERT_EQUAL_INT(0, cmd("CWD sub"));
    TEST_ASSERT_EQUAL_INT(FTP_MUDAR_DIR, s.accao);
    TEST_ASSERT_EQUAL_STRING(RAIZ "/sub", s.pendente);
    TEST_ASSERT_EQUAL_STRING("/sub", s.cwd); /* optimista: o ftpd.c repoe se falhar */
    cmd("PWD");
    TEST_ASSERT_NOT_NULL(strstr(r, "\"/sub\""));
}

/* Sem argumento e erro de sintaxe. Um 250 dizia ao cliente que a mudanca
 * aconteceu, e o cwd ficava onde estava. */
void test_cwd_sem_argumento_e_erro_de_sintaxe(void) {
    autenticar();
    cmd("CWD");
    assert_codigo("501");
    TEST_ASSERT_EQUAL_STRING("/", s.cwd);
    TEST_ASSERT_EQUAL_INT(FTP_NENHUMA, s.accao);
}

void test_cwd_para_fora_da_raiz_e_recusado_e_nao_mexe_no_cwd(void) {
    autenticar();
    cmd("CWD sub");
    cmd("CWD ../..");
    assert_codigo("550");
    TEST_ASSERT_EQUAL_STRING("/sub", s.cwd);
}

/* --- resposta que nao cabe ------------------------------------------------ */

/*
 * Meia resposta e pior do que nenhuma: o cliente le "21" e fica a espera do
 * resto para sempre, ou pior, casa o "5" com um erro que nao houve. -1 e o
 * chamador fecha a ligacao. Mesma regra do mqtt_payload.
 */
void test_resposta_que_nao_cabe_e_um_erro_e_nao_trunca(void) {
    autenticar();
    char curto[8];
    memset(curto, 'Z', sizeof curto);
    TEST_ASSERT_EQUAL_INT(-1, ftp_processar(&s, "SYST", RAIZ, UTILIZADOR, SENHA,
                                            curto, sizeof curto));
    TEST_ASSERT_EQUAL_STRING("", curto);
}

/* --- ftp_resolver: o que tem de recusar ----------------------------------- */

static int resolver(const char *cwd, const char *arg, char *saida, size_t max) {
    return ftp_resolver(RAIZ, cwd, arg, saida, max);
}

void test_resolver_recusa_ponto_ponto(void) {
    char p[FTP_CAMINHO_MAX];
    TEST_ASSERT_EQUAL_INT(-1, resolver("/", "..", p, sizeof p));
}

void test_resolver_recusa_subida_a_mais(void) {
    char p[FTP_CAMINHO_MAX];
    TEST_ASSERT_EQUAL_INT(-1, resolver("/", "a/../..", p, sizeof p));
}

void test_resolver_recusa_ponto_ponto_absoluto(void) {
    char p[FTP_CAMINHO_MAX];
    TEST_ASSERT_EQUAL_INT(-1, resolver("/", "/..", p, sizeof p));
}

/* A barra invertida e recusada em bloco, nao interpretada. O FatFs aceita '\'
 * como separador, portanto trata-la como um caracter qualquer de nome dava
 * uma segunda gramatica de caminho que este resolvedor nao ve. */
void test_resolver_recusa_barra_invertida(void) {
    char p[FTP_CAMINHO_MAX];
    TEST_ASSERT_EQUAL_INT(-1, resolver("/", "..\\", p, sizeof p));
    TEST_ASSERT_EQUAL_INT(-1, resolver("/", "sub\\x.txt", p, sizeof p));
}

/*
 * O piso comum do formato_identificador_valido, nada mais: '|', '\n' e '\r'.
 * Nao e "caracteres de controlo" — o '\t', o '\x01' e o '\x7f' passam, e
 * passam de proposito, porque o f_open do FatFs e que os recusa. O '\n' e o
 * '\r' entram nesta lista porque injectavam uma linha inteira na resposta de
 * controlo ou na listagem, que sao ambas protocolos de linha.
 */
void test_resolver_recusa_o_piso_do_formato_identificador(void) {
    char p[FTP_CAMINHO_MAX];
    TEST_ASSERT_EQUAL_INT(-1, resolver("/", "x\ny.txt", p, sizeof p));
    TEST_ASSERT_EQUAL_INT(-1, resolver("/", "x\ry.txt", p, sizeof p));
    TEST_ASSERT_EQUAL_INT(-1, resolver("/", "x|y.txt", p, sizeof p));
}

/*
 * Na FRONTEIRA, que e onde o off-by-one vive: "/sdcard" + "/x.txt" sao 13
 * bytes, portanto 14 e o primeiro `max` que chega (13 + o NUL) e 13 tem de
 * recusar. Um teste com 33 chars contra um buffer de 16 nunca tocava nisto.
 */
void test_resolver_recusa_o_que_nao_cabe_por_um_byte(void) {
    char p[32];
    TEST_ASSERT_EQUAL_INT(-1, resolver("/", "x.txt", p, 13));
    TEST_ASSERT_EQUAL_STRING("", p); /* e nao deixa metade escrita */
    TEST_ASSERT_EQUAL_INT(0, resolver("/", "x.txt", p, 14));
    TEST_ASSERT_EQUAL_STRING(RAIZ "/x.txt", p);
}

/*
 * A aspa e recusada a entrada em vez de duplicada na saida. O 257 do PWD
 * devolve o caminho ENTRE ASPAS, portanto uma aspa embebida fechava a string
 * a meio e o cliente lia outro caminho. Recusar e uma linha; o
 * RFC 959 duplica-a, mas duplicar e tratar o problema e nao o tirar, e nenhum
 * nome que o coletor gera leva aspas.
 */
void test_resolver_recusa_aspas(void) {
    char p[FTP_CAMINHO_MAX];
    TEST_ASSERT_EQUAL_INT(-1, resolver("/", "a\"b.txt", p, sizeof p));
}

/* Em FAT o ':' e separador de VOLUME — a mesma familia de problema da barra
 * invertida. O arquivo.c:60 ja o recusa; este modulo come texto da REDE e nao
 * pode ser o mais permissivo dos tres. */
void test_resolver_recusa_dois_pontos(void) {
    char p[FTP_CAMINHO_MAX];
    TEST_ASSERT_EQUAL_INT(-1, resolver("/", "0:x.txt", p, sizeof p));
}

/*
 * O teste que faltava, e que teria apanhado o FTP_CAMINHO_MAX a 128: o nome
 * VERDADEIRO no comprimento maximo de ids, e nao a fronteira de um `max`
 * inventado pelo teste.
 *
 * Formato do arquivo.h:18 — `<data>_<hub>-<coletor>_<tipo>[.pN].<ext>`, a data
 * PRIMEIRO — com hub_id e coletor_id a 47 (char[48] no config_agente.h). Com
 * o buffer a 128 isto dava 550 a um RETR de um `.parcial` legitimo, e quem
 * fosse debugar ia procurar credenciais e ACLs, nao comprimento de caminho.
 * O `.txt` selado passava por UM byte, por acaso.
 */
/* Os buffers do proprio teste sao FOLGADOS de proposito e nao derivados do
 * FTP_CAMINHO_MAX: se derivassem, encolher a constante encolhia tambem a prova
 * e o teste voltava a passar — que e exactamente o defeito que ele existe para
 * apanhar. */
#define NOME_FOLGA 256

void test_resolver_aceita_o_nome_mais_longo_que_o_coletor_gera(void) {
    char id_h[48], id_c[48], nome[NOME_FOLGA], p[NOME_FOLGA], esperado[NOME_FOLGA];
    memset(id_h, 'H', 47); id_h[47] = '\0';
    memset(id_c, 'C', 47); id_c[47] = '\0';

    /* `.p99` incluido: com as partes encadeadas o coletor gera mesmo este nome,
     * e e ele o mais longo — a parte 99 e o teto do ARQUIVO_PARTES_MAX. */
    snprintf(nome, sizeof nome, "2026-07-31_%s-%s_leituras.p99.parcial", id_h, id_c);
    TEST_ASSERT_EQUAL_INT(127, (int)strlen(nome));
    snprintf(esperado, sizeof esperado, RAIZ "/%s", nome);
    /* `max` e o buffer real da sessao, que e o que o ftp_processar usa. */
    TEST_ASSERT_EQUAL_INT(0, resolver("/", nome, p, FTP_CAMINHO_MAX));
    TEST_ASSERT_EQUAL_STRING(esperado, p);

    /* E o `.corrompido` do arquivo.c:350, que e o que mais se quer poder
     * puxar daqui — e o mais longo de todos. */
    char aparte[NOME_FOLGA];
    snprintf(aparte, sizeof aparte, "%s.corrompido", nome);
    TEST_ASSERT_EQUAL_INT(138, (int)strlen(aparte));
    snprintf(esperado, sizeof esperado, RAIZ "/%s", aparte);
    TEST_ASSERT_EQUAL_INT(0, resolver("/", aparte, p, FTP_CAMINHO_MAX));
    TEST_ASSERT_EQUAL_STRING(esperado, p);
}

/* E pela porta por onde ele chega de verdade: um RETR, autenticado. */
void test_retr_do_parcial_mais_longo_e_servido(void) {
    char id_h[48], id_c[48], linha[NOME_FOLGA];
    memset(id_h, 'H', 47); id_h[47] = '\0';
    memset(id_c, 'C', 47); id_c[47] = '\0';
    snprintf(linha, sizeof linha, "RETR 2026-07-31_%s-%s_leituras.p99.parcial",
             id_h, id_c);
    autenticar();
    TEST_ASSERT_EQUAL_INT(0, cmd(linha));
    TEST_ASSERT_EQUAL_INT(FTP_ENVIAR, s.accao);
}

/* E por isso o PWD nunca tem uma aspa para escapar: o cwd so vem do
 * resolvedor. Esta e a prova de que as duas pontas casam. */
void test_pwd_nunca_emite_aspas_a_mais(void) {
    autenticar();
    cmd("CWD a\"b");
    assert_codigo("550");
    cmd("PWD");
    TEST_ASSERT_EQUAL_STRING("257 \"/\"\r\n", r);
}

/* --- ftp_resolver: o que tem de aceitar ----------------------------------- */

void test_resolver_aceita_ponto(void) {
    char p[FTP_CAMINHO_MAX];
    TEST_ASSERT_EQUAL_INT(0, resolver("/sub", ".", p, sizeof p));
    TEST_ASSERT_EQUAL_STRING(RAIZ "/sub", p);
}

void test_resolver_aceita_nome_simples(void) {
    char p[FTP_CAMINHO_MAX];
    TEST_ASSERT_EQUAL_INT(0, resolver("/", "arquivo.txt", p, sizeof p));
    TEST_ASSERT_EQUAL_STRING(RAIZ "/arquivo.txt", p);
}

void test_resolver_aceita_subdirectorio(void) {
    char p[FTP_CAMINHO_MAX];
    TEST_ASSERT_EQUAL_INT(0, resolver("/", "subdir/x.txt", p, sizeof p));
    TEST_ASSERT_EQUAL_STRING(RAIZ "/subdir/x.txt", p);
}

void test_resolver_aceita_absoluto_dentro_da_raiz(void) {
    char p[FTP_CAMINHO_MAX];
    TEST_ASSERT_EQUAL_INT(0, resolver("/sub", "/x.txt", p, sizeof p));
    TEST_ASSERT_EQUAL_STRING(RAIZ "/x.txt", p);
}

void test_resolver_normaliza_barras_repetidas(void) {
    char p[FTP_CAMINHO_MAX];
    TEST_ASSERT_EQUAL_INT(0, resolver("/", "a//b.txt", p, sizeof p));
    TEST_ASSERT_EQUAL_STRING(RAIZ "/a/b.txt", p);
    TEST_ASSERT_EQUAL_INT(0, resolver("/", "//a/", p, sizeof p));
    TEST_ASSERT_EQUAL_STRING(RAIZ "/a", p);
}

void test_resolver_deixa_subir_ate_a_raiz_mas_nao_mais(void) {
    char p[FTP_CAMINHO_MAX];
    TEST_ASSERT_EQUAL_INT(0, resolver("/a/b", "..", p, sizeof p));
    TEST_ASSERT_EQUAL_STRING(RAIZ "/a", p);
    TEST_ASSERT_EQUAL_INT(0, resolver("/a/b", "../..", p, sizeof p));
    TEST_ASSERT_EQUAL_STRING(RAIZ "/", p);
    TEST_ASSERT_EQUAL_INT(-1, resolver("/a/b", "../../..", p, sizeof p));
}

/*
 * O caminho ABSOLUTO do cliente e absoluto DENTRO da raiz, nunca no host: um
 * "/etc/passwd" da "/sdcard/etc/passwd" e nao le nada de sistema. E a jaula a
 * funcionar — o cliente nao tem gramatica nenhuma para nomear o que esta fora.
 */
void test_resolver_prende_absoluto_de_fora_dentro_da_raiz(void) {
    char p[FTP_CAMINHO_MAX];
    TEST_ASSERT_EQUAL_INT(0, resolver("/", "/etc/passwd", p, sizeof p));
    TEST_ASSERT_EQUAL_STRING(RAIZ "/etc/passwd", p);
}

/* Raiz vazia da o caminho VIRTUAL, que e o que o CWD guarda na sessao. */
void test_resolver_com_raiz_vazia_da_o_caminho_virtual(void) {
    char p[FTP_CAMINHO_MAX];
    TEST_ASSERT_EQUAL_INT(0, ftp_resolver("", "/a", "b", p, sizeof p));
    TEST_ASSERT_EQUAL_STRING("/a/b", p);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_user_e_pass_certos_autenticam);
    RUN_TEST(test_senha_errada_e_recusada);
    RUN_TEST(test_senha_que_e_prefixo_da_boa_e_recusada);
    RUN_TEST(test_utilizador_errado_e_recusado_na_senha);
    RUN_TEST(test_pass_sem_user_e_recusado);
    RUN_TEST(test_segunda_tentativa_de_senha_exige_user_de_novo);
    RUN_TEST(test_credencial_por_preencher_nao_autentica_ninguem);
    RUN_TEST(test_comandos_antes_de_autenticar_sao_recusados);
    RUN_TEST(test_comandos_de_escrita_sao_recusados_mesmo_autenticado);
    RUN_TEST(test_port_nao_e_suportado);
    RUN_TEST(test_syst_responde_unix_l8);
    RUN_TEST(test_type_i_e_aceite);
    RUN_TEST(test_type_a_e_aceite);
    RUN_TEST(test_type_desconhecido_e_recusado);
    RUN_TEST(test_quit_fecha);
    RUN_TEST(test_comando_desconhecido);
    RUN_TEST(test_verbo_longo_nao_corrompe_a_sessao);
    RUN_TEST(test_comando_e_insensivel_a_maiusculas);
    RUN_TEST(test_pasv_deixa_a_resposta_ao_chamador);
    RUN_TEST(test_zero_bytes_deixa_a_resposta_vazia);
    RUN_TEST(test_retr_resolve_o_caminho_e_pede_envio);
    RUN_TEST(test_size_pede_tamanho);
    RUN_TEST(test_nlst_pede_listagem);
    RUN_TEST(test_list_sem_argumento_lista_o_cwd);
    RUN_TEST(test_argumento_e_sensivel_a_maiusculas);
    RUN_TEST(test_retr_para_fora_da_raiz_e_recusado);
    RUN_TEST(test_pwd_comeca_na_raiz);
    RUN_TEST(test_cwd_valido_pede_confirmacao_ao_chamador);
    RUN_TEST(test_cwd_sem_argumento_e_erro_de_sintaxe);
    RUN_TEST(test_cwd_para_fora_da_raiz_e_recusado_e_nao_mexe_no_cwd);
    RUN_TEST(test_pwd_nunca_emite_aspas_a_mais);
    RUN_TEST(test_resposta_que_nao_cabe_e_um_erro_e_nao_trunca);
    RUN_TEST(test_resolver_recusa_ponto_ponto);
    RUN_TEST(test_resolver_recusa_subida_a_mais);
    RUN_TEST(test_resolver_recusa_ponto_ponto_absoluto);
    RUN_TEST(test_resolver_recusa_barra_invertida);
    RUN_TEST(test_resolver_recusa_o_piso_do_formato_identificador);
    RUN_TEST(test_resolver_recusa_o_que_nao_cabe_por_um_byte);
    RUN_TEST(test_resolver_recusa_aspas);
    RUN_TEST(test_resolver_recusa_dois_pontos);
    RUN_TEST(test_resolver_aceita_o_nome_mais_longo_que_o_coletor_gera);
    RUN_TEST(test_retr_do_parcial_mais_longo_e_servido);
    RUN_TEST(test_resolver_aceita_ponto);
    RUN_TEST(test_resolver_aceita_nome_simples);
    RUN_TEST(test_resolver_aceita_subdirectorio);
    RUN_TEST(test_resolver_aceita_absoluto_dentro_da_raiz);
    RUN_TEST(test_resolver_normaliza_barras_repetidas);
    RUN_TEST(test_resolver_deixa_subir_ate_a_raiz_mas_nao_mais);
    RUN_TEST(test_resolver_prende_absoluto_de_fora_dentro_da_raiz);
    RUN_TEST(test_resolver_com_raiz_vazia_da_o_caminho_virtual);
    return UNITY_END();
}
