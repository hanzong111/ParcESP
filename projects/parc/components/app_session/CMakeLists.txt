# BACKEND part (device glue): UI <-> camera <-> backend client <-> Agora.
# app_session_map.c is pure C and is also compiled into the GSP simulator's live mode.
idf_component_register(SRCS "app_session.c" "app_session_map.c"
    INCLUDE_DIRS "include"
    REQUIRES app_ui app_backend
    PRIV_REQUIRES app_agora app_camera esp_timer freertos log)
