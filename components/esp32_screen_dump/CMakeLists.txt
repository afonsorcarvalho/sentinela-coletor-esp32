idf_component_register(SRCS "screen_dump.c" "touch_inject.c"
                       INCLUDE_DIRS "include"
                       REQUIRES esp_lcd driver esp_hw_support lvgl)
