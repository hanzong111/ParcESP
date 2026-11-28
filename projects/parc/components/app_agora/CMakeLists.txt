idf_component_register(SRCS "app_agora.c" "station_audio.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES agora_rtc esp-mosaico-bsp esp_driver_i2s freertos log)
