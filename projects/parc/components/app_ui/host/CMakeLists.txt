cmake_minimum_required(VERSION 3.20)
project(ui_backend LANGUAGES C)

if(NOT ESP_GSP_COMPONENT_DIR AND DEFINED ENV{ESP_GSP_COMPONENT_DIR})
    set(ESP_GSP_COMPONENT_DIR "$ENV{ESP_GSP_COMPONENT_DIR}")
endif()
if(NOT ESP_GSP_COMPONENT_DIR)
    foreach(candidate IN ITEMS
            "${CMAKE_CURRENT_LIST_DIR}/../../../managed_components/espressif__esp-gsp")
        get_filename_component(candidate "${candidate}" ABSOLUTE)
        if(EXISTS "${candidate}/tools/sim_bridge/CMakeLists.txt")
            set(ESP_GSP_COMPONENT_DIR "${candidate}")
            break()
        endif()
    endforeach()
endif()
if(NOT EXISTS "${ESP_GSP_COMPONENT_DIR}/tools/sim_bridge/CMakeLists.txt")
    message(FATAL_ERROR
        "Install espressif/esp-gsp first, or set ESP_GSP_COMPONENT_DIR")
endif()

add_subdirectory("${ESP_GSP_COMPONENT_DIR}/tools/sim_bridge" sim_bridge)
# Live mode (real backend over HTTP) needs libcurl and the managed cJSON; it reuses the
# device's parser (app_backend) and state mapper (app_session). Without them the
# simulator still builds with the in-process fake backend only.
set(PARC_COMPONENTS "${CMAKE_CURRENT_LIST_DIR}/../..")
set(PARC_CJSON "${PARC_COMPONENTS}/../managed_components/espressif__cjson/cJSON")
find_package(CURL QUIET)
set(UI_SOURCES ../app_ui.c ../src/station_model.c ../src/station_view.c ../src/buzz.c platform_pc.c sim_backend.c)
set(UI_INCLUDES ../include ../src)
if(CURL_FOUND AND EXISTS "${PARC_CJSON}/cJSON.c")
    list(APPEND UI_SOURCES live_backend.c
        "${PARC_COMPONENTS}/app_backend/state_json.c"
        "${PARC_COMPONENTS}/app_session/app_session_map.c"
        "${PARC_CJSON}/cJSON.c")
    list(APPEND UI_INCLUDES
        "${PARC_COMPONENTS}/app_backend/test/host/shim"
        "${PARC_COMPONENTS}/app_backend"
        "${PARC_COMPONENTS}/app_backend/include"
        "${PARC_COMPONENTS}/app_agora/include"
        "${PARC_COMPONENTS}/app_session/include"
        "${PARC_CJSON}")
    set(PARC_SIM_LIVE ON)
else()
    message(STATUS "ParcESP sim: live mode off (needs libcurl dev + idf.py reconfigure for cJSON)")
endif()

gsp_add_backend(ui_backend
    SOURCES ${UI_SOURCES}
    INCLUDE_DIRECTORIES ${UI_INCLUDES}
    SCENES ../ui/main.json)
if(PARC_SIM_LIVE)
    target_compile_definitions(ui_backend PRIVATE PARC_SIM_LIVE=1)
    target_link_libraries(ui_backend PRIVATE CURL::libcurl pthread)
endif()
