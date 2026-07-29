#include <string.h>
#include <unity.h>
#include "contrato/formato.h"
#include "contrato/fmt_num.h"

void setUp(void) {}
void tearDown(void) {}

static const char *SEED =
    "5cb25d3c4cd967bb566bce1a9d3ca5bb50ab0949048dbade5443ebf13edc29a9";

void test_fmt_valor_apara_zeros_mantendo_uma_casa(void) {
    char b[32];
    fmt_valor(19.8, b, sizeof b);   TEST_ASSERT_EQUAL_STRING("19.8", b);
    fmt_valor(20.05, b, sizeof b);  TEST_ASSERT_EQUAL_STRING("20.05", b);
    fmt_valor(18.0, b, sizeof b);   TEST_ASSERT_EQUAL_STRING("18.0", b);
    fmt_valor(-3.1, b, sizeof b);   TEST_ASSERT_EQUAL_STRING("-3.1", b);
}

void test_fmt_coef_sempre_quatro_casas(void) {
    char b[32];
    fmt_coef(0.965, b, sizeof b);   TEST_ASSERT_EQUAL_STRING("0.9650", b);
    fmt_coef(-0.12, b, sizeof b);   TEST_ASSERT_EQUAL_STRING("-0.1200", b);
}

void test_primeira_linha_bate_com_o_python(void) {
    char linha[512], hash[65];
    int n = formato_linha_leitura(linha, sizeof linha, SEED, 1,
        "2026-07-27T08:00:00-03:00", "SNR-EXP-TEMP-01", "AREA-EXPURGO",
        "temperatura", 19.8, "C", "4-20ma", "ok", 3, 0.9650, -0.1200, hash);
    TEST_ASSERT_GREATER_THAN_INT(0, n);
    TEST_ASSERT_EQUAL_STRING(
        "1|2026-07-27T08:00:00-03:00|SNR-EXP-TEMP-01|AREA-EXPURGO|temperatura|"
        "19.8|C|4-20ma|ok|3|0.9650|-0.1200|"
        "930cad814821e898ba99b106b3d9acea126d433180f60336b665a48b6fcec987", linha);
    TEST_ASSERT_EQUAL_STRING(
        "930cad814821e898ba99b106b3d9acea126d433180f60336b665a48b6fcec987", hash);
}

/* Reforcado apos revisao: a versao original descartava o retorno e nunca
 * olhava para `linha` — por causa do item 2 (novo_hash escrito antes do
 * buffer de saida ser confirmado), uma variante que retornasse -1 ainda
 * passava aqui antes desta correcao. Agora pina os tres: n, linha e hash. */
void test_segunda_linha_encadeia_no_hash_da_primeira(void) {
    char linha[512], hash[65];
    int n = formato_linha_leitura(linha, sizeof linha,
        "930cad814821e898ba99b106b3d9acea126d433180f60336b665a48b6fcec987", 2,
        "2026-07-27T08:01:00-03:00", "SNR-EXP-TEMP-01", "AREA-EXPURGO",
        "temperatura", 20.05, "C", "4-20ma", "ok", 3, 0.9650, -0.1200, hash);
    TEST_ASSERT_GREATER_THAN_INT(0, n);
    TEST_ASSERT_EQUAL_STRING(
        "2|2026-07-27T08:01:00-03:00|SNR-EXP-TEMP-01|AREA-EXPURGO|temperatura|"
        "20.05|C|4-20ma|ok|3|0.9650|-0.1200|"
        "3278eac82426e28f682f00ac1f009da14565ae2351bf39a54c641dd1f0014cef", linha);
    TEST_ASSERT_EQUAL_STRING(
        "3278eac82426e28f682f00ac1f009da14565ae2351bf39a54c641dd1f0014cef", hash);
}

/* Deviation 3: fmt_valor e a rotina mais arriscada da task — substituto
 * artesanal do str(float) do Python. Estes casos cobrem o que o plano nao
 * cobria: inteiros grandes, negativos, quatro casas significativas que nao
 * podem ser aparadas, e arredondamento de %.4f onde C e Python podem divergir
 * (ver relatorio da task para o raciocinio de cada um). */
void test_fmt_valor_inteiro_grande_mantem_uma_casa(void) {
    char b[32];
    fmt_valor(100.0, b, sizeof b);  TEST_ASSERT_EQUAL_STRING("100.0", b);
    fmt_valor(0.0, b, sizeof b);    TEST_ASSERT_EQUAL_STRING("0.0", b);
}

void test_fmt_valor_negativo_apara_para_uma_casa(void) {
    char b[32];
    fmt_valor(-18.0, b, sizeof b);  TEST_ASSERT_EQUAL_STRING("-18.0", b);
}

void test_fmt_valor_quatro_casas_significativas_nao_apara(void) {
    char b[32];
    fmt_valor(1.2345, b, sizeof b); TEST_ASSERT_EQUAL_STRING("1.2345", b);
}

/* %.4f arredonda 0.00005 para "0.0001" (o double de 0.00005 e ligeiramente
 * maior que o decimal exato — em printf("%.21f", 0.00005) ja aparece
 * "0.000050000000000000002", o excesso surge na 21a casa; %.20f nao mostra
 * nada). 2.00004 arredonda para "2.0000" -> aparado "2.0". 1.9999 fica
 * exato. Python str() mostraria "5e-05", "2.00004" e "1.9999" — diverge em
 * DOIS dos tres (0.00005 e 2.00004: o proprio valor emitido muda, nao so a
 * notacao — ver fmt_num.c); 1.9999 e byte-identico nas duas linguagens.
 * Documentado no relatorio; nao e para corrigir aqui, o hash e sobre o texto
 * que o C escreveu. */
void test_fmt_valor_arredondamento_quatro_casas_diverge_do_python(void) {
    char b[32];
    fmt_valor(0.00005, b, sizeof b); TEST_ASSERT_EQUAL_STRING("0.0001", b);
    fmt_valor(2.00004, b, sizeof b); TEST_ASSERT_EQUAL_STRING("2.0", b);
    fmt_valor(1.9999, b, sizeof b);  TEST_ASSERT_EQUAL_STRING("1.9999", b);
}

/* Buffer curto demais para o valor: snprintf trunca e sempre termina em NUL
 * dentro do espaco dado (contrato do proprio snprintf), entao nao ha
 * overflow — so uma string incompleta ("19." em vez de "19.8" com max=4).
 * b[8] com um byte-sentinela alem do limite de escrita (max=4): se
 * fmt_valor alguma vez escrever alem do que foi pedido, o sentinela cai e o
 * teste falha de forma limpa em vez de ser um comportamento indefinido. */
void test_fmt_valor_buffer_curto_trunca_sem_overflow(void) {
    char b[8];
    memset(b, 'X', sizeof b);
    fmt_valor(19.8, b, 4);
    TEST_ASSERT_EQUAL_STRING("19.", b);
    TEST_ASSERT_EQUAL_CHAR('X', b[4]);
}

/* Ramo `!ponto` de fmt_num.c: nenhum outro teste o alcanca, porque todo
 * valor finito com "%.4f" tem um ponto (ate um buffer de max=4 ainda produz
 * "19."). +infinito e o caso simples que nao tem ponto nenhum — mas
 * "inf"/"-inf"/"nan" nao matam a mutacao de apagar o `if (!ponto) return;`,
 * porque 'f'/'n' nao e '0' e o loop de apara sai logo na primeira iteracao.
 * 5.9e31 e o caso que mata: em v[32] o "%.4f" desse valor nao cabe com ponto
 * nenhum (fica truncado em digitos inteiros), e sem o guard o loop de apara
 * trata o ultimo caracter como se estivesse a aparar zeros de sobra e come
 * um digito real — divide o valor por 10 em silencio. */
void test_fmt_valor_infinito_nao_tem_ponto(void) {
    char b[32];
    fmt_valor(1.0 / 0.0, b, sizeof b);
    TEST_ASSERT_EQUAL_STRING("inf", b);
    fmt_valor(5.9e31, b, sizeof b);
    TEST_ASSERT_EQUAL_STRING("5900000000000000370646765587660", b);
}

/* Nenhum teste acima passa sensor_id/area_id invalido por formato_linha_leitura
 * — uma mutacao que desliga a checagem de formato_identificador_valido aqui
 * passa despercebida sem isto (achado por mutation testing na Task 2).
 * Tambem confere que `linha`/`hash` ficam intocados no caminho -1: um
 * chamador que ignore o -1 nao pode herdar um hash de uma linha nunca
 * escrita (item 2 da revisao). */
void test_linha_leitura_rejeita_sensor_id_com_pipe(void) {
    char linha[512], hash[65];
    memset(linha, 'X', sizeof linha);
    memset(hash, 'X', sizeof hash);
    int n = formato_linha_leitura(linha, sizeof linha, SEED, 1,
        "2026-07-27T08:00:00-03:00", "SNR|MAU", "AREA-EXPURGO",
        "temperatura", 19.8, "C", "4-20ma", "ok", 3, 0.9650, -0.1200, hash);
    TEST_ASSERT_EQUAL_INT(-1, n);
    TEST_ASSERT_EQUAL_CHAR('X', linha[0]);
    TEST_ASSERT_EQUAL_CHAR('X', hash[0]);
}

void test_linha_leitura_rejeita_area_id_com_pipe(void) {
    char linha[512], hash[65];
    memset(linha, 'X', sizeof linha);
    memset(hash, 'X', sizeof hash);
    int n = formato_linha_leitura(linha, sizeof linha, SEED, 1,
        "2026-07-27T08:00:00-03:00", "SNR-EXP-TEMP-01", "AREA|MAU",
        "temperatura", 19.8, "C", "4-20ma", "ok", 3, 0.9650, -0.1200, hash);
    TEST_ASSERT_EQUAL_INT(-1, n);
    TEST_ASSERT_EQUAL_CHAR('X', linha[0]);
    TEST_ASSERT_EQUAL_CHAR('X', hash[0]);
}

/* Item 2 da revisao: `saida` curto demais tem de devolver -1 SEM escrever
 * `novo_hash` — esse out-param e o unico jeito de a cadeia avancar, entao um
 * chamador que so olhe para o -1 e continue nao pode herdar um hash valido
 * para uma linha que nunca foi escrita. Sentinela em `hash` prova que a
 * escrita nao aconteceu. */
void test_linha_leitura_com_saida_curta_nao_escreve_hash(void) {
    char linha[8], hash[65];
    memset(linha, 'X', sizeof linha);
    memset(hash, 'X', sizeof hash);
    int n = formato_linha_leitura(linha, sizeof linha, SEED, 1,
        "2026-07-27T08:00:00-03:00", "SNR-EXP-TEMP-01", "AREA-EXPURGO",
        "temperatura", 19.8, "C", "4-20ma", "ok", 3, 0.9650, -0.1200, hash);
    TEST_ASSERT_EQUAL_INT(-1, n);
    TEST_ASSERT_EQUAL_CHAR('X', hash[0]);
    TEST_ASSERT_EQUAL_CHAR('X', linha[0]);
}

/* A fronteira exacta do `+ 66`: 167 chars + NUL = 168 bytes. Um +65 no lugar
 * do +66 passa em todo o resto da suite — o snprintf final corta um hex e o
 * retorno mente sobre o comprimento. Sem este teste, essa constante nao esta
 * verificada por nada. */
void test_linha_leitura_fronteira_exacta_do_buffer(void) {
    char justo[168], curto[167], hash[65];
    int n = formato_linha_leitura(justo, sizeof justo, SEED, 1,
        "2026-07-27T08:00:00-03:00", "SNR-EXP-TEMP-01", "AREA-EXPURGO",
        "temperatura", 19.8, "C", "4-20ma", "ok", 3, 0.9650, -0.1200, hash);
    TEST_ASSERT_EQUAL_INT(167, n);
    TEST_ASSERT_EQUAL_size_t((size_t)n, strlen(justo));   /* nada truncado */
    memset(hash, 'X', sizeof hash);
    TEST_ASSERT_EQUAL_INT(-1, formato_linha_leitura(curto, sizeof curto, SEED, 1,
        "2026-07-27T08:00:00-03:00", "SNR-EXP-TEMP-01", "AREA-EXPURGO",
        "temperatura", 19.8, "C", "4-20ma", "ok", 3, 0.9650, -0.1200, hash));
    TEST_ASSERT_EQUAL_CHAR('X', hash[0]);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_fmt_valor_apara_zeros_mantendo_uma_casa);
    RUN_TEST(test_fmt_coef_sempre_quatro_casas);
    RUN_TEST(test_primeira_linha_bate_com_o_python);
    RUN_TEST(test_segunda_linha_encadeia_no_hash_da_primeira);
    RUN_TEST(test_fmt_valor_inteiro_grande_mantem_uma_casa);
    RUN_TEST(test_fmt_valor_negativo_apara_para_uma_casa);
    RUN_TEST(test_fmt_valor_quatro_casas_significativas_nao_apara);
    RUN_TEST(test_fmt_valor_arredondamento_quatro_casas_diverge_do_python);
    RUN_TEST(test_fmt_valor_buffer_curto_trunca_sem_overflow);
    RUN_TEST(test_fmt_valor_infinito_nao_tem_ponto);
    RUN_TEST(test_linha_leitura_rejeita_sensor_id_com_pipe);
    RUN_TEST(test_linha_leitura_rejeita_area_id_com_pipe);
    RUN_TEST(test_linha_leitura_com_saida_curta_nao_escreve_hash);
    RUN_TEST(test_linha_leitura_fronteira_exacta_do_buffer);
    return UNITY_END();
}
