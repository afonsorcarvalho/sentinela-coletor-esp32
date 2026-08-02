#ifndef REDE_MQTT_CLIENTE_H
#define REDE_MQTT_CLIENTE_H

/*
 * Cliente MQTT: telemetria, alarme, status retido e LWT.
 *
 * MQTT e conveniencia, nao prova. A fonte de verdade e o ficheiro assinado no
 * cartao — por isso publicacao falhada NUNCA propaga erro para o ciclo de
 * leitura, e as publicacoes de telemetria vao em QoS 0. Perder uma amostra em
 * tempo real e um incomodo; parar de medir por causa disso seria um defeito.
 */

/*
 * Le broker, coletor_id e hub_id do NVS (escritos pela tela de configuracao) e
 * liga. Devolve 0 se arrancou, -1 se nao ha broker configurado.
 *
 * Diverge do plano, que passava tudo por argumento: o wifi ja le do NVS por
 * dentro, e ter duas convencoes para a mesma coisa no mesmo firmware custa mais
 * do que a flexibilidade que dava.
 */
int mqtt_iniciar(void);

int mqtt_ligado(void);

/*
 * O `coletor_id` do BOOTSTRAP (NVS "coletor"/"coletor_id", com "COL-TEST-01"
 * por omissao). E ele que decide todos os topicos, incluindo aquele em que a
 * config chega — portanto e a referencia contra a qual o `coletor_id` que vem
 * DENTRO da config tem de bater. O da config decide o nome do ficheiro no
 * cartao e o cabecalho assinado; uma discordancia entre os dois nao tem sintoma
 * nenhum ate um auditor por o ficheiro ao lado do broker.
 *
 * Le o NVS na primeira chamada, portanto e valido antes de mqtt_iniciar() — o
 * config_agente_iniciar() corre primeiro de proposito (a config e retida) e
 * precisa da referencia nessa altura.
 */
const char *mqtt_coletor_id(void);

/* Vazio enquanto nao houver falha. Distingue "sem rede" de "auth recusada",
 * que o design §5.2 exige: o primeiro e erro de campo, o segundo e erro de
 * cadastro no Odoo, e um "erro" generico manda o tecnico ao sitio errado. */
const char *mqtt_motivo_falha(void);

int mqtt_publicar_telemetria(const char *sensor_id, const char *timestamp,
                             const char *tipo_medida, double valor,
                             const char *unidade, const char *area_id,
                             const char *status);

int mqtt_publicar_alarme(const char *sensor_id, const char *timestamp,
                         const char *area_id, const char *tipo_medida,
                         const char *tipo_evento, const char *tipo_violacao,
                         double valor, int tem_min, double lmin,
                         int tem_max, double lmax);

/* Retido: e o que a SPA le para saber que o coletor existe e esta vivo.
 * Os dois minimos de heap vem MEDIDOS de fora, como ja vem o rssi: quem mede e
 * o batimento da coleta, que os manda no mesmo instante para aqui e para o
 * eventos.log. Medidos aqui dentro, as duas saidas passavam a trazer numeros de
 * momentos diferentes e deixavam de se poder cruzar depois do incidente.
 * Ver mqtt_payload.h para porque sao os minimos, e so eles. */
int mqtt_publicar_status(unsigned config_version_aplicada, unsigned long uptime_s,
                         unsigned long sd_livre_kb, int rssi,
                         unsigned long heap_int_min_b, unsigned long heap_dma_min_b);

/* Chamado quando chega config retida no topico do coletor. Alimenta a T11. */
void mqtt_registrar_callback_config(void (*cb)(const char *payload, int len));

#endif
