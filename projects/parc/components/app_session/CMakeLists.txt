# BACKEND part (device glue): UI <-> camera <-> backend client <-> Agora.
idf_component_register(SRCS "app_session.c"
    INCLUDE_DIRS "include"
    REQUIRES app_ui
    PRIV_REQUIRES app_agora app_backend app_camera esp_timer freertos log)
