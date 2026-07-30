# Glob só de .c: src/ é o componente "main" e passou a ter idf_component.yml,
# que o CMake não sabe compilar.

FILE(GLOB_RECURSE app_sources ${CMAKE_SOURCE_DIR}/src/*.c)

idf_component_register(SRCS ${app_sources}
                       INCLUDE_DIRS "."
                       REQUIRES esp_lcd driver esp_timer nvs_flash esp32_screen_dump
                                mbedtls
                                fatfs sdmmc esp_driver_sdspi
                                esp_wifi esp_netif esp_event lwip mqtt)
