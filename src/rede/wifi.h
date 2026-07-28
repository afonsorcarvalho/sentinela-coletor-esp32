#ifndef REDE_WIFI_H
#define REDE_WIFI_H

/*
 * WiFi em modo estacao. As credenciais vem do NVS ("coletor"/"wifi_ssid" e
 * "wifi_senha"), escritas pela tela de configuracao — nunca do codigo.
 */

/*
 * Arranca a stack e tenta ligar, sem bloquear. Devolve 0 se a stack subiu e ha
 * credenciais para tentar, -1 se nao ha SSID gravado (caso em que nao ha nada a
 * fazer senao ir ao painel escreve-lo), -2 se a stack falhou.
 *
 * Nao bloqueia de proposito: uma camara fria nao para de precisar de ser
 * mostrada no vidro por o AP estar em baixo, e o coletor tem de arrancar e
 * medir mesmo sem rede nenhuma.
 */
int wifi_iniciar(void);

int wifi_ligado(void);

/* Vazio se nunca ligou. Alimentam a tela de diagnostico. */
const char *wifi_ssid(void);
int wifi_rssi(void);

#endif
