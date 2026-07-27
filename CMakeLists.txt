cmake_minimum_required(VERSION 3.16.0)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)

# O componente LVGL do IDF liga CONFIG_LV_CONF_SKIP por default e ignoraria o
# nosso lv_conf.h. LV_CONF_PATH tem prioridade sobre o SKIP
# (lvgl/src/lv_conf_internal.h). CMAKE_CURRENT_LIST_DIR vem com barras normais,
# por isso serve dentro de uma string C mesmo no Windows.
idf_build_set_property(COMPILE_OPTIONS "-DLV_CONF_PATH=\"${CMAKE_CURRENT_LIST_DIR}/lv_conf.h\"" APPEND)
project(ESP32-S3-TOUCH-LCD-4.3B)
