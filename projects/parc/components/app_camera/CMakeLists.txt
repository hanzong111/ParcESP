# Camera photos for app_session (owner: to be agreed). Real camera by default;
# CONFIG_PARC_CAMERA_FAKE returns the embedded test label instead.
idf_component_register(SRCS "app_camera.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES log esp_timer heap mosaico_module_camera espressif__esp_new_jpeg
    EMBED_FILES "test_images/label_ord2000.jpg")

# The BSP's mosaico_module_camera patches the SC101IOT sensor driver in
# managed_components with `git -C <project> apply`. Our app lives in a subfolder of the
# ParcESP repo, where `git apply` silently skips paths outside that subfolder, so the
# patch is reported "already applied" but never lands and the SC101IOT camera delivers
# no frames. Apply it here with `patch` when its marker is missing.
set(_parc_sc101 "${PROJECT_DIR}/managed_components/espressif__esp_cam_sensor/sensors/sc101iot/sc101iot.c")
set(_parc_sc101_patch
    "${PROJECT_DIR}/../../submodule/esp-mosaico-bsp/components/mosaico_module_camera/patches/esp-cam-sensor-sc101iot-pclk-delay.patch")
if(EXISTS "${_parc_sc101}" AND EXISTS "${_parc_sc101_patch}")
    file(READ "${_parc_sc101}" _parc_sc101_src)
    string(FIND "${_parc_sc101_src}" "SC101IOT_PCLK_DELAY_STEP" _parc_sc101_found)
    if(_parc_sc101_found EQUAL -1)
        execute_process(COMMAND patch -p1 --forward --silent -i "${_parc_sc101_patch}"
                        WORKING_DIRECTORY "${PROJECT_DIR}"
                        RESULT_VARIABLE _parc_sc101_result)
        if(_parc_sc101_result EQUAL 0)
            message(STATUS "app_camera: applied SC101IOT PCLK delay patch")
        else()
            message(WARNING "app_camera: could not apply the SC101IOT PCLK delay patch; "
                            "the SC101IOT camera may deliver no frames")
        endif()
    endif()
endif()
