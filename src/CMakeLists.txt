# Glob só de .c: src/ é o componente "main" e passou a ter idf_component.yml,
# que o CMake não sabe compilar.

FILE(GLOB_RECURSE app_sources ${CMAKE_SOURCE_DIR}/src/*.c)

# src/vendor/ fica DE FORA do alvo. O cJSON vendorizado (1.7.18, copiado do
# próprio pacote do ESP-IDF) existe só para o env:native, que não tem
# componentes do IDF; compilá-lo aqui também daria dois cJSON no mesmo link,
# porque o componente `json` do IDF traz exactamente o mesmo ficheiro.
LIST(FILTER app_sources EXCLUDE REGEX "/src/vendor/")

idf_component_register(SRCS ${app_sources}
                       INCLUDE_DIRS "."
                       REQUIRES esp_lcd driver esp_timer nvs_flash esp32_screen_dump
                                mbedtls json
                                fatfs sdmmc esp_driver_sdspi
                                esp_wifi esp_netif esp_event lwip mqtt)
