# Camera (owner to be decided). The stub embeds a test label photo.
idf_component_register(SRCS "app_camera.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES log
    EMBED_FILES "test_images/label_ord1001.jpg")
