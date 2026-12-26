include("${CMAKE_CURRENT_LIST_DIR}/../../board.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/../../../../common/sources.cmake")
if(ASTER_BOARD_AUDIO_ADAPTER)
    include("${ASTER_BOARD_AUDIO_ADAPTER}")
endif()

set(media_sources)
set(media_deps)
if(ASTER_BOARD_MEDIA_PLAYER)
    list(APPEND media_sources ${ASTER_COMMON_MEDIA_SOURCES} player.c hifi_playlist.c bt_audio.c)
    list(APPEND media_deps nvs_flash)
    if(CONFIG_IDF_TARGET_ESP32S31)
        list(APPEND media_sources "${ASTER_COMMON_ROOT}/audio/aster_audio_prefetch.c")
        option(PRISM_ENABLE_S31_DMA_PLANNER "Opt-in S31 DMA allocation stage snapshots" OFF)
        if(PRISM_ENABLE_S31_DMA_PLANNER)
            list(APPEND media_sources "prism_dma_planner.c")
            list(APPEND media_deps esp_timer)
        endif()
        option(PRISM_ENABLE_S31_DMA_AWARE_ALLOC "Experimental high-rate DMA-first allocation policy" OFF)
        if(PRISM_ENABLE_S31_DMA_AWARE_ALLOC)
            list(APPEND media_sources "prism_dma_policy.c")
        endif()
        option(PRISM_ENABLE_S31_AUDIO_QOS "PCM watermark resource scheduling" ON)
        if(PRISM_ENABLE_S31_AUDIO_QOS)
            list(APPEND media_sources "${ASTER_COMMON_ROOT}/audio/aster_audio_qos.c")
        endif()
    endif()
    if(ASTER_BOARD_BT_AUDIO_NAME)
        list(APPEND media_deps bt console nvs_flash)
        if(CONFIG_BT_ENABLED AND CONFIG_BT_CLASSIC_ENABLED)
            list(APPEND media_sources bt_avrcp.c bt_cover.c bt_source.c)
        endif()
    endif()
    if(ASTER_BOARD_AUDIO_SPECTRUM)
        list(APPEND media_sources "${ASTER_COMMON_ROOT}/audio/aster_audio_spectrum.c")
    endif()
elseif(ASTER_BOARD_BT_AUDIO_NAME OR ASTER_BOARD_AUDIO_SPECTRUM)
    message(FATAL_ERROR "Bluetooth audio and spectrum require ASTER_BOARD_MEDIA_PLAYER")
endif()
if(NOT ASTER_BOARD_AUDIO_SOURCES)
    message(FATAL_ERROR "Declare the board audio port in aster_board.cmake")
endif()

idf_component_register(
    SRCS ${ASTER_BOARD_AUDIO_SOURCES} ${media_sources} ${ASTER_COMMON_AUDIO_SOURCES}
         "${ASTER_PLATFORM_AUDIO}/audio.c" "${ASTER_PLATFORM_AUDIO}/audio_effect_engine.c"
         "${ASTER_PLATFORM_AUDIO}/audio_file_reader.c" "${ASTER_PLATFORM_AUDIO}/audio_lyrics.c"
         "${ASTER_PLATFORM_AUDIO}/minimp3_impl.c"
    INCLUDE_DIRS "." "../../../../contract/include" "../../../../common/audio"
                 "${ASTER_PLATFORM_AUDIO}" "../../../../modules/minimp3"
    PRIV_INCLUDE_DIRS "../../../../third_party/dr_libs" "../../../../common/port"
                      ${ASTER_BOARD_AUDIO_INCLUDE_DIRS}
    PRIV_REQUIRES ${media_deps} ${ASTER_BOARD_AUDIO_REQUIRES}
    REQUIRES aster_render esp_driver_i2c esp_driver_i2s esp_driver_gpio freertos)

target_compile_definitions(${COMPONENT_LIB}
    PUBLIC CONFIG_ASTER_AUDIO=1 CONFIG_ASTER_AUDIO_RATE=16000
           CONFIG_ASTER_AUDIO_CHANNELS=2 CONFIG_ASTER_AUDIO_BITS=16
    PRIVATE ${ASTER_BOARD_AUDIO_DEFINITIONS})
if(ASTER_BOARD_MEDIA_PLAYER)
    target_compile_definitions(${COMPONENT_LIB} PUBLIC ASTER_IDF_MEDIA_PLAYER=1)
    if(CONFIG_IDF_TARGET_ESP32S31)
        target_compile_definitions(${COMPONENT_LIB} PRIVATE ASTER_S31_AUDIO_PREFETCH=1)
        if(PRISM_ENABLE_S31_DMA_PLANNER)
            target_compile_definitions(${COMPONENT_LIB} PUBLIC ASTER_S31_DMA_PLANNER=1)
        endif()
        if(PRISM_ENABLE_S31_DMA_AWARE_ALLOC)
            target_compile_definitions(${COMPONENT_LIB} PRIVATE ASTER_S31_DMA_AWARE_ALLOC=1)
        endif()
        if(PRISM_ENABLE_S31_AUDIO_QOS)
            target_compile_definitions(${COMPONENT_LIB} PUBLIC ASTER_S31_AUDIO_QOS=1)
        endif()
    endif()
endif()
if(ASTER_BOARD_BT_AUDIO_NAME AND CONFIG_BT_ENABLED AND CONFIG_BT_CLASSIC_ENABLED)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE
        ASTER_IDF_BT_AUDIO=1 "ASTER_IDF_BT_NAME=\"${ASTER_BOARD_BT_AUDIO_NAME}\"")
endif()
if(ASTER_BOARD_AUDIO_SPECTRUM)
    target_compile_definitions(${COMPONENT_LIB} PUBLIC ASTER_AUDIO_SPECTRUM_ENABLED=1)
endif()

# S31 native wired TX only. Independent clock and DMA knobs for controlled A/B.
if(CONFIG_IDF_TARGET_ESP32S31 AND ASTER_BOARD_MEDIA_PLAYER)
    option(PRISM_ENABLE_S31_PCM_BUFFER "Use asynchronous decoded PCM buffer for native high-rate playback" ON)
    set(PRISM_S31_PCM_STACK_MODE "internal" CACHE STRING "S31 FLAC PCM stack: internal, psram-prefer, internal-8k")
    set_property(CACHE PRISM_S31_PCM_STACK_MODE PROPERTY STRINGS internal psram-prefer internal-8k)
    if(NOT PRISM_S31_PCM_STACK_MODE MATCHES "^(internal|psram-prefer|internal-8k)$")
        message(FATAL_ERROR "Invalid PRISM_S31_PCM_STACK_MODE")
    endif()
    if(NOT PRISM_S31_PCM_STACK_MODE STREQUAL "internal")
        if(NOT PRISM_ENABLE_S31_PCM_BUFFER)
            message(FATAL_ERROR "PCM stack experiment requires S31 PCM buffer")
        endif()
        # aster_ui owns the OS backend; PUBLIC passes the task-placement flag.
        target_compile_definitions(${COMPONENT_LIB} PUBLIC ASTER_S31_AUDIO_TASK_PLACEMENT=1)
        if(PRISM_S31_PCM_STACK_MODE STREQUAL "psram-prefer")
            target_compile_definitions(${COMPONENT_LIB} PRIVATE ASTER_S31_PCM_STACK_PSRAM=1)
        endif()
    endif()
    set(PRISM_S31_PCM_BUFFER_KIB "384" CACHE STRING "Decoded PCM PSRAM ring size (KiB)")
    set_property(CACHE PRISM_S31_PCM_BUFFER_KIB PROPERTY STRINGS 128 256 384 512)
    if(NOT PRISM_S31_PCM_BUFFER_KIB MATCHES "^(128|256|384|512)$")
        message(FATAL_ERROR "PRISM_S31_PCM_BUFFER_KIB must be 128, 256, 384 or 512")
    endif()
    if(PRISM_ENABLE_S31_PCM_BUFFER)
        target_compile_definitions(${COMPONENT_LIB} PRIVATE ASTER_S31_PCM_BUFFER=1
            ASTER_S31_PCM_BUFFER_KIB=${PRISM_S31_PCM_BUFFER_KIB})
    endif()
    option(PRISM_ENABLE_S31_HIRES_APLL "Use APLL and 256x MCLK for 88.2/96 kHz native TX" ON)
    set(PRISM_S31_HIRES_DMA_DESC "16" CACHE STRING "Native high-rate DMA tier: 8 (legacy 128 frames), 12/16/26 (256 frames)")
    set_property(CACHE PRISM_S31_HIRES_DMA_DESC PROPERTY STRINGS 8 12 16 26)
    if(NOT PRISM_S31_HIRES_DMA_DESC MATCHES "^(8|12|16|26)$")
        message(FATAL_ERROR "PRISM_S31_HIRES_DMA_DESC must be 8, 12, 16 or 26")
    endif()
    target_compile_definitions(${COMPONENT_LIB} PUBLIC ASTER_S31_HIRES_PROFILE=1
        PRIVATE ASTER_S31_HIRES_APLL=$<BOOL:${PRISM_ENABLE_S31_HIRES_APLL}>
                ASTER_S31_HIRES_DMA_DESC=${PRISM_S31_HIRES_DMA_DESC})
endif()
