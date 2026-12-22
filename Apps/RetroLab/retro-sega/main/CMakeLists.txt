include("$ENV{TACTILITY_SDK_PATH}/TactilitySDK.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/../../common/RetroLab.cmake")

file(GLOB_RECURSE APP_SOURCES Source/*.cpp)

# SMS Plus GX (GPL-2.0-or-later) with BSD-3-Clause Z80 and MAME SN76489 cores.
# See third_party/README.md.
set(SEGA_DIR "${RETROLAB_THIRD_PARTY_DIR}/smsplus-gx")
set(SEGA_SOURCE_DIR "${SEGA_DIR}/source")
set(SEGA_SOURCES
    "Source/sega_core.c"
    "${SEGA_SOURCE_DIR}/loadrom.c"
    "${SEGA_SOURCE_DIR}/memz80.c"
    "${SEGA_SOURCE_DIR}/pio.c"
    "${SEGA_SOURCE_DIR}/render.c"
    "${SEGA_SOURCE_DIR}/sms.c"
    "${SEGA_SOURCE_DIR}/state.c"
    "${SEGA_SOURCE_DIR}/system.c"
    "${SEGA_SOURCE_DIR}/tms.c"
    "${SEGA_SOURCE_DIR}/vdp.c"
    "${SEGA_SOURCE_DIR}/cpu_cores/z80/z80.c"
    "${SEGA_SOURCE_DIR}/sound/sound.c"
    "${SEGA_SOURCE_DIR}/sound/fmintf.c"
    "${SEGA_SOURCE_DIR}/sound/ym2413.c"
    "${SEGA_SOURCE_DIR}/sound/mame_sn76489/sn76489.c"
)

tactility_component_register(
    SRCS ${APP_SOURCES} ${SEGA_SOURCES} ${RETROLAB_GFX_SOURCES} ${RETROLAB_HAL_SOURCES}
    INCLUDE_DIRS "Source" "Source/sega_compat" "${SEGA_SOURCE_DIR}" "${SEGA_SOURCE_DIR}/cpu_cores/z80" "${SEGA_SOURCE_DIR}/sound" "${SEGA_SOURCE_DIR}/sound/mame_sn76489" ${RETROLAB_INCLUDE_DIRS}
    REQUIRES TactilitySDK ${RETROLAB_REQUIRES}
)

if (NOT DEFINED COMPONENT_LIB)
    set(COMPONENT_LIB ${PROJECT_NAME})
endif()

target_compile_definitions(${COMPONENT_LIB} PRIVATE RETROLAB_APP_ID="tactility.retrolab.sega")
set_source_files_properties(${SEGA_SOURCES} PROPERTIES COMPILE_FLAGS "-std=gnu11 -O3 -fjump-tables -fomit-frame-pointer -fbuiltin -funroll-loops -w -Wno-error -DUSE_Z80 -DNOZIP_SUPPORT -DMAME_PSG -DLSB_FIRST")
retrolab_finalize_target(${COMPONENT_LIB})
