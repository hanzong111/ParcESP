# BACKEND part (device-side client of the backend/ server).
idf_component_register(SRCS "app_backend.c"
    INCLUDE_DIRS "include"
    REQUIRES app_agora
    PRIV_REQUIRES log)
