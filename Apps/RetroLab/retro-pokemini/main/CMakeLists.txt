include("$ENV{TACTILITY_SDK_PATH}/TactilitySDK.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/../../common/RetroLab.cmake")

file(GLOB_RECURSE APP_SOURCES Source/*.cpp)

# PokeMini (GPL-3.0-or-later). See third_party/README.md.
set(POKEMINI_DIR "${RETROLAB_THIRD_PARTY_DIR}/pokemini")
set(POKEMINI_LIBRETRO_COMMON "${POKEMINI_DIR}/libretro-common")
set(POKEMINI_SOURCES
    "Source/pokemini_core.c"
    "${POKEMINI_DIR}/freebios/freebios.c"
    "${POKEMINI_DIR}/resource/PokeMini_ColorPal.c"
    "${POKEMINI_DIR}/source/CommandLine.c"
    "${POKEMINI_DIR}/source/Hardware.c"
    "${POKEMINI_DIR}/source/Joystick.c"
    "${POKEMINI_DIR}/source/MinxAudio.c"
    "${POKEMINI_DIR}/source/MinxColorPRC.c"
    "${POKEMINI_DIR}/source/MinxCPU.c"
    "${POKEMINI_DIR}/source/MinxCPU_CE.c"
    "${POKEMINI_DIR}/source/MinxCPU_CF.c"
    "${POKEMINI_DIR}/source/MinxCPU_SP.c"
    "${POKEMINI_DIR}/source/MinxCPU_XX.c"
    "${POKEMINI_DIR}/source/MinxIO.c"
    "${POKEMINI_DIR}/source/MinxIRQ.c"
    "${POKEMINI_DIR}/source/MinxLCD.c"
    "${POKEMINI_DIR}/source/MinxPRC.c"
    "${POKEMINI_DIR}/source/MinxTimers.c"
    "${POKEMINI_DIR}/source/Multicart.c"
    "${POKEMINI_DIR}/source/PMCommon.c"
    "${POKEMINI_DIR}/source/PokeMini.c"
    "${POKEMINI_DIR}/source/Video.c"
    "${POKEMINI_DIR}/source/Video_x1.c"
    "${POKEMINI_DIR}/source/Video_x2.c"
    "${POKEMINI_DIR}/source/Video_x3.c"
    "${POKEMINI_DIR}/source/Video_x4.c"
    "${POKEMINI_DIR}/source/Video_x5.c"
    "${POKEMINI_DIR}/source/Video_x6.c"
    "${POKEMINI_DIR}/source/Video_x7.c"
    "${POKEMINI_LIBRETRO_COMMON}/compat/compat_posix_string.c"
    "${POKEMINI_LIBRETRO_COMMON}/compat/compat_snprintf.c"
    "${POKEMINI_LIBRETRO_COMMON}/compat/compat_strcasestr.c"
    "${POKEMINI_LIBRETRO_COMMON}/compat/compat_strl.c"
    "${POKEMINI_LIBRETRO_COMMON}/compat/fopen_utf8.c"
    "${POKEMINI_LIBRETRO_COMMON}/encodings/encoding_utf.c"
    "${POKEMINI_LIBRETRO_COMMON}/file/file_path.c"
    "${POKEMINI_LIBRETRO_COMMON}/file/file_path_io.c"
    "${POKEMINI_LIBRETRO_COMMON}/streams/file_stream.c"
    "${POKEMINI_LIBRETRO_COMMON}/streams/file_stream_transforms.c"
    "${POKEMINI_LIBRETRO_COMMON}/streams/memory_stream.c"
    "${POKEMINI_LIBRETRO_COMMON}/string/stdstring.c"
    "${POKEMINI_LIBRETRO_COMMON}/time/rtime.c"
    "${POKEMINI_LIBRETRO_COMMON}/vfs/vfs_implementation.c"
)

tactility_component_register(
    SRCS ${APP_SOURCES} ${POKEMINI_SOURCES} ${RETROLAB_GFX_SOURCES} ${RETROLAB_HAL_SOURCES}
    INCLUDE_DIRS "Source" "${POKEMINI_DIR}/source" "${POKEMINI_DIR}/resource" "${POKEMINI_DIR}/freebios" "${POKEMINI_LIBRETRO_COMMON}/include" ${RETROLAB_INCLUDE_DIRS}
    REQUIRES TactilitySDK ${RETROLAB_REQUIRES}
)

if (NOT DEFINED COMPONENT_LIB)
    set(COMPONENT_LIB ${PROJECT_NAME})
endif()

target_compile_definitions(${COMPONENT_LIB} PRIVATE RETROLAB_APP_ID="tactility.retrolab.pokemini")
set_source_files_properties(${POKEMINI_SOURCES} PROPERTIES COMPILE_FLAGS "-std=gnu11 -O3 -fjump-tables -fomit-frame-pointer -fbuiltin -funroll-loops -w -Wno-error -D__LIBRETRO__ -DPERFORMANCE")
retrolab_finalize_target(${COMPONENT_LIB})
