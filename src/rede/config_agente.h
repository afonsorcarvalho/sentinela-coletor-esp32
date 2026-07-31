#ifndef REDE_CONFIG_AGENTE_H
#define REDE_CONFIG_AGENTE_H

#include <stddef.h>

#include "medicao/leitor.h"

/*
 * Agente de configuracao: recebe a config retida do Odoo por MQTT, valida-a,
 * guarda-a no NVS e passa a ser a fonte dos identificadores e dos limiares.
 *
 * PORQUE E QUE ISTO E CRITICO: os quatro ids daqui entram no CABECALHO
 * CANONICO de um ficheiro que a seguir e assinado, e formam tambem o nome do
 * ficheiro no cartao. Um '\n' num deles forja uma linha de cabecalho dentro da
 * regiao hasheada; um ".." forma um caminho que nao e o deste coletor. Por isso
 * a validacao esta AQUI, na entrada, e nao no arquivo.c: recusar a jusante
 * transformaria um erro de cadastro numa falha de gravacao, que e pior.
 *
 * ================== ESQUEMA DA MENSAGEM (o contrato) ======================
 *
 * Topico: sentinela/config/coletor/{coletor_id}  [retido, QoS 1]
 * Contraparte que TEM de produzir exactamente isto:
 *   `api/config_publisher.py` do repositorio odoo_sentinela — hoje ele publica
 *   YAML por SFTP para o hub Raspberry Pi e EXCLUI identidade e credenciais.
 *   O publicador por coletor ainda nao existe; este esquema espelha o dict que
 *   o serializador do Odoo ja monta por canal, para que escreve-lo seja uma
 *   transformacao pequena e nao um segundo esquema.
 *
 * {
 *   "config_version": 7,                 // OBRIGATORIO, inteiro
 *   "coletor_id": "COL-ESP32-01",        // OBRIGATORIO, segmento de caminho
 *   "hub_id":     "HUB-0001A2F3",        // OBRIGATORIO, segmento de caminho
 *   "cliente_id": "CLI-000123",          // OBRIGATORIO, segmento de caminho
 *   "site_id":    "SITE-0001",           // OBRIGATORIO, segmento de caminho
 *   "timezone_offset": "-03:00",         // opcional, default "-03:00"
 *   "intervalo_leitura_s": 60,           // opcional, default 60, >= 1
 *   "alarme_n": 3,                       // opcional, default 3, >= 1
 *   "alarme_margem": 0.0,                // opcional, default 0.0
 *   "canais": [ {                        // opcional, no maximo 16
 *     "ch": 1,                           // OBRIGATORIO, 1..255
 *     "sensor_id": "SNR-EXP-TEMP-01",    // OBRIGATORIO
 *     "area_id": "AREA-EXPURGO",         // pode ser null (relacao vazia no Odoo)
 *     "tipo_medida": "temperatura",      // pode ser null
 *     "unidade": "C",
 *     "protocolo_origem": "4-20ma",
 *     "map":  {"in": [4,20], "out": [-50,150]},   // SO se usa_map
 *     "faixa_min": -40.0, "faixa_max": 140.0,     // SO se usa_faixa, cada um
 *     "filtro": {"tipo":"ewma","alpha":0.3},      // SO se filtro_tipo != none
 *     "calibracao": {"cert_ver":3,"ganho":0.965,"offset":-0.12},  // sempre
 *     "limite_min": 18.0, "limite_max": 22.0,     // cada um opcional
 *     "registro": 40001                  // so do driver `generico`: IGNORADO
 *   } ]
 * }
 *
 * A ausencia significa alguma coisa, e nao e o mesmo que zero:
 *   sem `map`        -> tem_map = 0, sem escala
 *   sem `faixa_*`    -> sem gate de plausibilidade desse lado
 *   sem `filtro`     -> alpha = 0, que o codigo ja trata como EWMA desligado
 *   sem `calibracao` -> cert_ver 0, ganho 1.0, offset 0.0
 *   sem `limite_*`   -> sem limiar de alarme desse lado
 *
 * LACUNA CONHECIDA: o serializador do Odoo NAO emite `limite_min`/`limite_max`
 * — os limiares vivem noutro modelo (`alarm_threshold`). Estao aqui como chaves
 * opcionais de topo do canal, e o publicador por coletor tem de fazer o join.
 * Ate la um coletor so tem limiares se vierem do fallback regulatorio.
 *
 * ==========================================================================
 *
 * cJSON: no alvo vem do componente `json` do ESP-IDF; no env:native e a copia
 * vendorizada em src/vendor/cjson (mesma versao, 1.7.18, tirada do proprio
 * pacote do IDF para os dois lados nao divergirem).
 */

#define CONFIG_MAX_CANAIS 16

/*
 * Tecto do payload aceite e do blob gravado no NVS. Payload maior e RECUSADO,
 * nao truncado — meia config e pior do que nenhuma.
 *
 * O numero e MEDIDO, nao redondo: um canal com todas as chaves e ids curtos
 * ("SNR-EXP-TEMP-01") sao 335 bytes, e 16 desses com o envelope dao 5 590. Mas
 * os campos aceitam ate 47/47/31/15/15 caracteres, e nesse pior caso legitimo o
 * canal chega a ~430 bytes e o total a ~7,2 kB — 6 kB recusava um cadastro
 * valido. 8 kB cobre-o com folga.
 *
 * CUSTO NO NVS: a particao `nvs` tem 64 kB e guarda tambem `ec_priv`, a chave
 * privada que NAO SE RECUPERA. Um blob de 8 kB sao 12,5% dela, em paginas de
 * 4 kB. Se o cadastro real se aproximar disto, mover a config para uma particao
 * propria antes do enrolment — depois de haver chaves em campo ja nao se
 * redimensiona nada sem as perder.
 */
#define CONFIG_JSON_MAX 8192

typedef struct {
    unsigned config_version;
    unsigned intervalo_leitura_s;
    unsigned alarme_n;
    double alarme_margem;
    char coletor_id[48];
    char hub_id[48];
    char cliente_id[48];
    char site_id[48];
    char tz_offset[8];
    canal_cfg_t canais[CONFIG_MAX_CANAIS];
    size_t n_canais;
} config_t;

/*
 * Parse + validacao. Devolve 0 em sucesso, -1 se o JSON nao parseia, se faltar
 * `config_version`, se algum campo nao couber no seu campo (nunca trunca), se
 * um identificador for invalido, ou se vierem mais de CONFIG_MAX_CANAIS canais
 * — um canal deixado de fora em silencio e um sensor que deixa de ser
 * registado sem sinal nenhum.
 *
 * Em -1, `saida` fica ZERADO — sem identidade, sem canais, sem limiares. Nunca
 * meio preenchido e nunca com restos de uma config anterior. Quem aplica usa
 * config_aplicar, que so toca na vigente em sucesso.
 */
int config_parse(const char *json, size_t len, config_t *saida);

/*
 * A config parseia e valida, mas nomeia OUTRO coletor. Nao e o mesmo que
 * invalida: e um erro de cadastro do lado do Odoo, e merece uma mensagem que o
 * diga em vez de se confundir com JSON partido.
 *
 * Porque e que isto tem de ser recusado: ha DOIS coletor_id neste firmware. O
 * do bootstrap (NVS, mqtt_coletor_id()) decide os topicos, incluindo aquele em
 * que esta mensagem chegou; o que vem aqui dentro decide o nome do ficheiro no
 * cartao e o cabecalho ASSINADO. Aceitar uma config que nomeia outro coletor
 * poe o aparelho a selar prova em nome de terceiros, e a discordancia nao tem
 * sintoma nenhum ate alguem por o ficheiro ao lado do broker. Uma config
 * destinada a outro coletor a chegar ao nosso topico e erro de cadastro, nao um
 * pedido de mudanca de nome.
 */
#define CONFIG_ERRO_OUTRO_COLETOR (-3)

/*
 * Aplica um payload a `vigente`. Devolve:
 *    0  aplicada — `vigente` passou a ser a nova
 *   -1  recusada (nao parseia ou nao valida) — `vigente` fica INTACTA
 *   -2  ignorada por `config_version` <= a da vigente — `vigente` fica INTACTA
 *   -3  o `coletor_id` da config nao e `coletor_esperado` — `vigente` INTACTA
 *
 * `coletor_esperado` e o id do topico subscrito. Vazio ou NULL recusa TUDO com
 * -3: sem referencia nao ha como saber se a config e para este aparelho, e o
 * lado seguro dessa duvida e nao aceitar.
 *
 * A vigente so e substituida depois de a nova estar inteira e validada.
 */
int config_aplicar(config_t *vigente, const char *json, size_t len,
                   const char *coletor_esperado);

/*
 * Fallback regulatorio RDC 15, para quando NAO ha config nenhuma: nunca operar
 * sem limiar definido (DESIGN §5). Temperatura 18-22 C no expurgo, 20-24 C no
 * preparo e na esterilizacao, pressao diferencial minima de 2,5 Pa;
 * intervalo 60 s, N=3, margem 0.
 *
 * NAO inventa identidade: os quatro ids ficam VAZIOS de proposito. Sem cadastro
 * o coletor pode vigiar e avisar, mas nao pode selar prova em nome de ninguem.
 */
void config_padrao_rdc15(config_t *c);

/* 1 se os quatro ids estao preenchidos, ou seja se esta config chega para
 * nomear e selar um arquivo. O fallback devolve 0. */
int config_identidade_completa(const config_t *c);

#ifdef ESP_PLATFORM
/*
 * NAO ha getter que devolva ponteiro para a config em vigor, e e de proposito.
 * Ela e substituida por uma copia de 4 968 bytes feita na tarefa do esp-mqtt;
 * um leitor com ponteiro apanharia, uma vez por muitas, meia tabela de canais
 * velha e meia nova — e uma tabela de canais meio trocada e leituras atribuidas
 * ao sensor errado. Estas duas levam a trava por dentro.
 *
 * Quem precisar dos canais (a task de ligacao ao arquivo) tira um INSTANTANEO
 * com config_copiar_vigente e trabalha sobre ele: o arquivo diario tem de ficar
 * preso a config com que o ficheiro foi aberto, senao o cabecalho canonico,
 * hasheado uma vez na criacao, deixa de descrever o resto do dia.
 */
unsigned config_versao_aplicada(void);
void config_copiar_vigente(config_t *destino);

/*
 * Grava o JSON CRU no NVS ("coletor"/"config"). So o blob: a versao ja vai
 * dentro do JSON e um segundo sitio com o mesmo numero e um sitio a poder
 * discordar. Cru e nao a struct: a struct muda de forma com o
 * firmware e um blob antigo relido como struct nova e lixo silencioso; o JSON
 * volta a passar pela MESMA validacao no arranque seguinte.
 *
 * Diverge do plano na assinatura (que era so `const config_t *`): o texto cru
 * nao esta na struct e mete-lo la ou guardar um ponteiro pendurado num estatico
 * eram as duas alternativas, ambas piores.
 *
 * AVISO: o namespace "coletor" guarda tambem `ec_priv`, a chave privada que NAO
 * SE RECUPERA. Nunca chamar nvs_flash_erase por causa de um NVS cheio.
 */
int config_salvar_nvs(const config_t *c, const char *json, size_t len);

/* Le o blob e re-parseia. 0 em sucesso; -1 se nao ha nada gravado, se nao cabe
 * em CONFIG_JSON_MAX ou se o que la esta ja nao valida. */
int config_carregar_nvs(config_t *c);

/*
 * Arranque: carrega do NVS, e se nao houver nada usa o fallback regulatorio.
 * Regista o callback de config no cliente MQTT — chamar ANTES de mqtt_iniciar,
 * senao a config retida pode chegar antes de haver quem a ouca.
 *
 * Precisa do NVS ja inicializado. Quem o faz no arranque e o
 * `assinador_iniciar()`, chamado logo acima no main.c — NAO o ui_iniciar(),
 * como este comentario dizia e nunca foi verdade (o ui_iniciar so trata do
 * I2C, do painel, do toque e do LVGL). A ordem no main.c e portanto carga
 * util: assinador -> config -> wifi/mqtt. Sem NVS, o mqtt_coletor_id() nao le
 * o id gravado, a config gravada e recusada por nomear "outro" coletor, e o
 * coletor cai no fallback sem identidade — ou seja, sem arquivo nenhum.
 */
void config_agente_iniciar(void);
#endif

#endif
