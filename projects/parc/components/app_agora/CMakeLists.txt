# AGORA part. When the real SDK is added, list it under REQUIRES/PRIV_REQUIRES here only.
idf_component_register(SRCS "app_agora.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES log)
