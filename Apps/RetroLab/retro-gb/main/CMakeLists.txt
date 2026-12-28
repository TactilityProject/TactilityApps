include("$ENV{TACTILITY_SDK_PATH}/TactilitySDK.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/../../common/RetroLab.cmake")

file(GLOB_RECURSE APP_SOURCES Source/*.cpp)

# Walnut-CGB (MIT) + miniGB APU (MIT). See third_party/README.md.
set(WALNUT_DIR "${RETROLAB_THIRD_PARTY_DIR}/walnut")
set(WALNUT_SOURCES
    "Source/walnut_core.c"
    "${WALNUT_DIR}/minigb_apu/minigb_apu.c"
)

tactility_component_register(
    SRCS ${APP_SOURCES} ${WALNUT_SOURCES} ${RETROLAB_GFX_SOURCES} ${RETROLAB_HAL_SOURCES}
    INCLUDE_DIRS "Source" "${WALNUT_DIR}" "${WALNUT_DIR}/minigb_apu" ${RETROLAB_INCLUDE_DIRS}
    REQUIRES TactilitySDK ${RETROLAB_REQUIRES}
)

if (NOT DEFINED COMPONENT_LIB)
    set(COMPONENT_LIB ${PROJECT_NAME})
endif()

target_compile_definitions(${COMPONENT_LIB} PRIVATE RETROLAB_APP_ID="tactility.retrolab.gb")
set_source_files_properties(${WALNUT_SOURCES} PROPERTIES COMPILE_FLAGS "-std=gnu11 -O3 -fjump-tables -fomit-frame-pointer -fbuiltin -funroll-loops -w -Wno-error -DAUDIO_SAMPLE_RATE=22050 -DMINIGB_APU_AUDIO_FORMAT_S16SYS")
retrolab_finalize_target(${COMPONENT_LIB})
