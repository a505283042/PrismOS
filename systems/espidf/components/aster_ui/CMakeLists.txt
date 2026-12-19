set(UI "${CMAKE_CURRENT_LIST_DIR}/../../../zephyr/ui")
include(${CMAKE_CURRENT_LIST_DIR}/../../../../common/sources.cmake)
set(SETUP "${CMAKE_CURRENT_LIST_DIR}/../../../../third_party/qrcodegen")
idf_component_register(SRCS ${ASTER_COMMON_POWER_UI} "ui.c" "platform.c" "wifi.c" "${UI}/launcher/ui_shell.c" "${UI}/launcher/ui_shell_lifecycle.c" "${UI}/launcher/ui_shell_input.c" "${UI}/launcher/ui_shell_state.c" "${UI}/launcher/ui_shell_settings.c" "${UI}/launcher/theme_probe.c" "${UI}/launcher/flux.c" "${UI}/launcher/flux_font.c"
    ${ASTER_COMMON_DEVICE_SOURCES} ${ASTER_COMMON_OS_SOURCES} "../../port/device.c" "../../port/os.c"
    ${ASTER_COMMON_SERVICE_SOURCES} "../../../shared/port/services.c"
    ${ASTER_COMMON_PORT_CHECK}
    ${ASTER_COMMON_DEPLOY} "../../../shared/port/deploy_ui.c"
    ${ASTER_COMMON_NETWORK_PORT} "../../../shared/port/network.c"
    "../../../../platform/esp32s3/touch_ui.c" "${UI}/gesture.c" "${UI}/qpanel.c" "${UI}/wifi_settings.c" "${UI}/ui_splash.c"
    INCLUDE_DIRS "." "${UI}/launcher" "../../../../platform/esp32s3"
    REQUIRES aster_runtime aster_render aster_audio aster_connectivity esp_driver_ledc)
target_sources(${COMPONENT_LIB} PRIVATE "${UI}/../../shared/setup/setup_ui.c" "${SETUP}/qrcodegen.c")
target_include_directories(${COMPONENT_LIB} PRIVATE "${SETUP}")
target_compile_definitions(${COMPONENT_LIB} PRIVATE CONFIG_ASTER_FIRST_BOOT=1 CONFIG_ASTER_LAUNCHER_FLUX=1 CONFIG_ASTER_WIFI=1
    CONFIG_ASTER_FLUX_ART_CACHE=8
    )
if(NOT CONFIG_ASTER_BOARD_ID OR NOT CONFIG_ASTER_DISPLAY_WIDTH OR NOT CONFIG_ASTER_DISPLAY_HEIGHT)
    message(FATAL_ERROR "Board must declare ASTER_BOARD_ID and its own display geometry")
endif()
target_compile_definitions(${COMPONENT_LIB} PRIVATE
    CONFIG_ASTER_DISPLAY_WIDTH=${CONFIG_ASTER_DISPLAY_WIDTH}
    CONFIG_ASTER_DISPLAY_HEIGHT=${CONFIG_ASTER_DISPLAY_HEIGHT}
    "CONFIG_ASTER_BOARD_ID=\"${CONFIG_ASTER_BOARD_ID}\"")

# Same parser and adapter as the Windows-native desktop. Do not enable on
# other boards or in default firmware images; no ABI or guest runtime changes.
if(PRISM_EXTERNAL_THEME_POC)
    if(NOT CONFIG_ASTER_BOARD_FAKEPOD_S31 OR NOT CONFIG_IDF_TARGET_ESP32S31 OR
       NOT CONFIG_ASTER_BOARD_ID STREQUAL "fakepod-s31" OR
       NOT CONFIG_ASTER_DISPLAY_WIDTH EQUAL 460 OR NOT CONFIG_ASTER_DISPLAY_HEIGHT EQUAL 460)
        message(FATAL_ERROR "PRISM_EXTERNAL_THEME_POC requires FakePod ESP32-S31 460x460")
    endif()
    set(PRISM_THEME "${CMAKE_CURRENT_LIST_DIR}/../../../../common/theme")
    target_sources(${COMPONENT_LIB} PRIVATE
        "${UI}/launcher/theme_external_poc.c"
        "${PRISM_THEME}/prism_theme_layout.c")
    target_include_directories(${COMPONENT_LIB} PRIVATE "${PRISM_THEME}")
    target_compile_definitions(${COMPONENT_LIB} PRIVATE CONFIG_PRISM_EXTERNAL_THEME_POC=1)
    message(STATUS "PrismOS external desktop POC enabled for FakePod S31")
endif()
