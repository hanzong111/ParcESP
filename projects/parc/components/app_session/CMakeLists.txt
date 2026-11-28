# BACKEND part (glue): joins frontend, backend client and Agora.
idf_component_register(SRCS "app_session.c"
    INCLUDE_DIRS "include"
    REQUIRES app_ui
    PRIV_REQUIRES app_agora app_backend freertos log)
