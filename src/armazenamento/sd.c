#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "driver/sdspi_host.h"
#include "driver/spi_common.h"
#include "esp_log.h"
#include "esp_vfs_fat.h"
#include "sdmmc_cmd.h"

#include "armazenamento/sd.h"
#include "ui/ui.h"

static const char *TAG = "sd";

/* Slot TF da placa (wiki Waveshare, "TF Card Interface"). O CS nao esta aqui
 * porque nao e um GPIO: e o EXIO4 do CH422G. */
#define PINO_MOSI 11
#define PINO_SCK  12
#define PINO_MISO 13

#define HOST_SPI SPI2_HOST

static sdmmc_card_t *cartao;
static int montado;

/*
 * O sdspi do IDF so sabe baixar um GPIO para seleccionar o cartao, e aqui o CS
 * vive atras de um I2C. O sdmmc_host_t expoe do_transaction precisamente para
 * este caso: embrulha-se a transaccao inteira entre as duas escritas do
 * expansor. Custa ~100 us por comando SD, que se amortiza em transferencias
 * multi-sector.
 *
 * ponytail: sendo o cartao o unico dispositivo do barramento SPI, ha a hipotese
 * de deixar o CS permanentemente baixo e poupar as duas escritas. Nao foi feito
 * porque alguns cartoes precisam de ver o CS subir para libertar o estado de
 * ocupado, e uma falha intermitente na escrita da prova custa mais do que os
 * microssegundos poupados. Se o debito vier a incomodar, e aqui que se mexe.
 */
static esp_err_t transaccao_com_cs(int slot, sdmmc_command_t *cmd) {
    ui_exio_sd_cs(1);
    esp_err_t err = sdspi_host_do_transaction(slot, cmd);
    ui_exio_sd_cs(0);
    return err;
}

/*
 * Montar nao prova que escreve. Um cartao com sectores gastos monta e falha na
 * primeira gravacao, e nesse caso e melhor saber ao arranque do que descobrir
 * quando houver uma leitura para guardar.
 */
static int autoteste_escrita(void) {
    const char *caminho = SD_PONTO_MONTAGEM "/.autoteste.tmp";
    const char *marca = "SD_OK";
    char lido[16] = {0};

    FILE *f = fopen(caminho, "w");
    if (!f) { ESP_LOGE(TAG, "autoteste: nao abriu para escrita"); return -1; }
    size_t escritos = fwrite(marca, 1, strlen(marca), f);
    fclose(f);
    if (escritos != strlen(marca)) { ESP_LOGE(TAG, "autoteste: escrita curta"); return -1; }

    f = fopen(caminho, "r");
    if (!f) { ESP_LOGE(TAG, "autoteste: nao releu"); return -1; }
    size_t lidos = fread(lido, 1, sizeof lido - 1, f);
    fclose(f);
    remove(caminho);

    if (lidos != strlen(marca) || strcmp(lido, marca) != 0) {
        ESP_LOGE(TAG, "autoteste: leu de volta \"%s\"", lido);
        return -1;
    }
    return 0;
}

int armazenamento_montar_sd(void) {
    if (montado) return 0;

    spi_bus_config_t bus = {
        .mosi_io_num = PINO_MOSI,
        .miso_io_num = PINO_MISO,
        .sclk_io_num = PINO_SCK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = 4096,
    };
    esp_err_t err = spi_bus_initialize(HOST_SPI, &bus, SPI_DMA_CH_AUTO);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(TAG, "spi_bus_initialize: %s", esp_err_to_name(err));
        return -1;
    }

    sdspi_device_config_t dev = SDSPI_DEVICE_CONFIG_DEFAULT();
    dev.host_id = HOST_SPI;
    dev.gpio_cs = SDSPI_SLOT_NO_CS;   /* ninguem mexe no CS por hardware */
    dev.gpio_cd = SDSPI_SLOT_NO_CD;
    dev.gpio_wp = SDSPI_SLOT_NO_WP;

    esp_vfs_fat_mount_config_t mcfg = {
        .format_if_mount_failed = false,  /* ver o cabecalho do .h */
        .max_files = 5,
        .allocation_unit_size = 16 * 1024,
    };

    /* Escada de frequencias: cartoes velhos ou fios longos nao aguentam o topo,
     * e o modo de falha e nao montar de todo. Desce-se ate montar. */
    static const int KHZ[] = {20000, 10000, 4000, 400};
    for (size_t i = 0; i < sizeof KHZ / sizeof KHZ[0]; i++) {
        sdmmc_host_t host = SDSPI_HOST_DEFAULT();
        host.slot = HOST_SPI;
        host.max_freq_khz = KHZ[i];
        host.do_transaction = &transaccao_com_cs;

        err = esp_vfs_fat_sdspi_mount(SD_PONTO_MONTAGEM, &host, &dev, &mcfg, &cartao);
        if (err == ESP_OK) {
            ESP_LOGI(TAG, "montado a %d kHz", KHZ[i]);
            break;
        }
        ESP_LOGW(TAG, "montagem a %d kHz falhou: %s", KHZ[i], esp_err_to_name(err));
    }

    if (err != ESP_OK) {
        /* O erro 13 do FatFs chega aqui como ESP_FAIL e e quase sempre tabela de
         * particoes GPT — o FatFs do IDF quer MBR. Vale a pena dize-lo, senao o
         * proximo a ver isto vai desconfiar do cartao. */
        ESP_LOGE(TAG, "cartao nao montou. Verificar FAT32 e tabela MBR (nao GPT).");
        return -1;
    }

    if (autoteste_escrita() != 0) {
        ESP_LOGE(TAG, "montou mas nao escreve; a desmontar");
        esp_vfs_fat_sdcard_unmount(SD_PONTO_MONTAGEM, cartao);
        cartao = NULL;
        return -1;
    }

    montado = 1;
    sdmmc_card_print_info(stdout, cartao);
    return 0;
}

int armazenamento_montado(void) { return montado; }

int armazenamento_espaco_kb(unsigned long *livre_kb, unsigned long *total_kb) {
    if (!montado) return -1;
    uint64_t total_bytes = 0, livre_bytes = 0;
    if (esp_vfs_fat_info(SD_PONTO_MONTAGEM, &total_bytes, &livre_bytes) != ESP_OK) return -1;
    if (total_kb) *total_kb = (unsigned long)(total_bytes / 1024);
    if (livre_kb) *livre_kb = (unsigned long)(livre_bytes / 1024);
    return 0;
}

int armazenamento_anexar_linha(const char *caminho, const char *linha) {
    if (!montado) return -1;

    FILE *f = fopen(caminho, "a");
    if (!f) return -1;

    int falhou = (fprintf(f, "%s\n", linha) < 0);

    /* fflush leva ao VFS, fsync leva ao cartao. Sem o segundo a linha pode
     * viver so na cache do FatFs, e o contrato exige flush por linha. */
    if (!falhou && fflush(f) != 0) falhou = 1;
    if (!falhou && fsync(fileno(f)) != 0) falhou = 1;

    fclose(f);
    return falhou ? -1 : 0;
}
