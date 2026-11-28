# BACKEND part: the device's HTTP client for backend/.
idf_component_register(SRCS "app_backend.c" "state_json.c"
    INCLUDE_DIRS "include"
    REQUIRES app_agora
    PRIV_REQUIRES esp_http_client mbedtls log)
