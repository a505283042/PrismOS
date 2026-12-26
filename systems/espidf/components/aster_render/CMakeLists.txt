include(${CMAKE_CURRENT_LIST_DIR}/../../../../common/sources.cmake)
set(ROOT "${CMAKE_CURRENT_LIST_DIR}/../../../..")
set(UI "${ROOT}/systems/zephyr/ui")
set(IMG "${ROOT}/modules/imgdec")
include(${ROOT}/common/setup/assets.cmake)
# Only ESP32-S31 compiles the cover JPEG accelerator.
# Important: IDF discovers REQUIRES before Kconfig CONFIG_IDF_TARGET_* is
# available; declare esp_driver_jpeg unconditionally in idf_component_register
# below. Otherwise the source is built without driver/jpeg_decode.h includes.
set(ASTER_HIFI_COVER_SOURCES "")
if(CONFIG_IDF_TARGET_ESP32S31)
    set(ASTER_HIFI_COVER_SOURCES "hifi_cover_accel.c" "stage_c_bench.c")
endif()
file(GLOB_RECURSE LV_SOURCES "${ROOT}/third_party/lvgl/src/*.c")
list(FILTER LV_SOURCES EXCLUDE REGEX "/(examples|tests|demos|libs)/")
list(FILTER LV_SOURCES EXCLUDE REGEX "/stdlib/(uefi|rtthread|micropython)/")
idf_component_register(SRCS "port.c" "ppa_fill.c" "render_workers.c" ${ASTER_HIFI_COVER_SOURCES} "${ASTER_SYSTEM_FONT}"
    "${UI}/ui_gfx.c" "${UI}/pp_gfx.c" "${UI}/ui_font.c" "${UI}/font_sd.c" "${UI}/flux_draw.c"
    "${IMG}/imgdec.c" "${IMG}/imgdec_jpg.c" "${IMG}/imgdec_png.c"
    "${ROOT}/third_party/lvgl/src/libs/bin_decoder/lv_bin_decoder.c"
    "${ROOT}/third_party/lvgl/src/libs/rle/lv_rle.c"
    "${IMG}/vendor/tjpgd.c" "${IMG}/vendor/miniz.c" ${LV_SOURCES}
    INCLUDE_DIRS ${ASTER_COMMON_INCLUDE_DIRS} "." "compat" "${UI}" "${ROOT}/contract/include" "${ROOT}/platform"
      "${ROOT}/systems/zephyr/core" "${ROOT}/systems/zephyr/services"
      "${ROOT}/modules/prettypoly" "${IMG}" "${ROOT}/third_party/lvgl" "${ROOT}/third_party/lvgl/src"
    REQUIRES esp_timer heap log esp_driver_ppa esp_driver_jpeg esp_driver_dma fatfs)
add_dependencies(${COMPONENT_LIB} aster_system_fonts)
target_compile_definitions(${COMPONENT_LIB} PUBLIC ASTER_SYSTEM_ESP_IDF=1 CONFIG_ASTER_LAUNCHER_FLUX=1 LV_LVGL_H_INCLUDE_SIMPLE
    ASTER_PLAT_MAX_TOUCH=5
    "LV_CONF_PATH=\"${UI}/lv_conf.h\"" CONFIG_ASTER_LVGL_MEM_KB=256
    CONFIG_ASTER_IMGDEC_JPG=1 CONFIG_ASTER_IMGDEC_PNG=1)
target_compile_options(${COMPONENT_LIB} PRIVATE -include "${CMAKE_CURRENT_LIST_DIR}/compat/zephyr/sys/util.h"
    -DMINIZ_NO_ARCHIVE_APIS -DMINIZ_NO_STDIO -DMINIZ_NO_TIME
    -Wno-error -Wno-unused-function -Wno-unused-variable)

# The LVGL config must agree with aster_ui when the opt-in theme uses lv_line.
option(PRISM_ENABLE_FAIRY_EXPERIMENT "Enable the local Fairy theme experiment" OFF)
if(PRISM_ENABLE_FAIRY_EXPERIMENT)
    target_compile_definitions(${COMPONENT_LIB} PUBLIC PRISM_FAIRY_EXPERIMENT=1)
endif()

# Shared opt-in DMA allocation policy; no dependency on the audio component.
if(CONFIG_IDF_TARGET_ESP32S31)
    option(PRISM_ENABLE_S31_DMA_AWARE_ALLOC "Experimental high-rate DMA-first allocation policy" OFF)
    if(PRISM_ENABLE_S31_DMA_AWARE_ALLOC)
        target_compile_definitions(${COMPONENT_LIB} PRIVATE ASTER_S31_DMA_AWARE_ALLOC=1)
        target_include_directories(${COMPONENT_LIB} PRIVATE "${ROOT}/common/audio")
    endif()
endif()
