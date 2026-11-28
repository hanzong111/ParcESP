# BACKEND part: station Wi-Fi so the device can reach backend/.
idf_component_register(SRCS "app_wifi.c"
    INCLUDE_DIRS "include"
    REQUIRES app_config
    PRIV_REQUIRES esp_wifi esp_netif esp_event freertos log)
