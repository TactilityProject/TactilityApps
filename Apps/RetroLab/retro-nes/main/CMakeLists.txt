include("$ENV{TACTILITY_SDK_PATH}/TactilitySDK.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/../../common/RetroLab.cmake")

file(GLOB_RECURSE APP_SOURCES Source/*.cpp)

# nofrendo NES core (LGPL-2.0-only, converted to GPL-3.0-only under LGPL-2.0
# section 3). See third_party/README.md.
set(NOFRENDO_DIR "${RETROLAB_THIRD_PARTY_DIR}/nofrendo")
set(NOFRENDO_SOURCES
    "Source/nofrendo_core.c"
    "${NOFRENDO_DIR}/nofrendo.c"
    "${NOFRENDO_DIR}/nes/apu.c"
    "${NOFRENDO_DIR}/nes/cpu.c"
    "${NOFRENDO_DIR}/nes/input.c"
    "${NOFRENDO_DIR}/nes/mem.c"
    "${NOFRENDO_DIR}/nes/mmc.c"
    "${NOFRENDO_DIR}/nes/nes.c"
    "${NOFRENDO_DIR}/nes/ppu.c"
    "${NOFRENDO_DIR}/nes/rom.c"
    "${NOFRENDO_DIR}/nes/state.c"
)
file(GLOB NOFRENDO_MAPPER_SOURCES "${NOFRENDO_DIR}/mappers/*.c")
list(APPEND NOFRENDO_SOURCES ${NOFRENDO_MAPPER_SOURCES})

tactility_component_register(
    SRCS ${APP_SOURCES} ${NOFRENDO_SOURCES} ${RETROLAB_GFX_SOURCES} ${RETROLAB_HAL_SOURCES}
    INCLUDE_DIRS "Source" "${NOFRENDO_DIR}" ${RETROLAB_INCLUDE_DIRS}
    REQUIRES TactilitySDK ${RETROLAB_REQUIRES}
)

if (NOT DEFINED COMPONENT_LIB)
    set(COMPONENT_LIB ${PROJECT_NAME})
endif()

target_compile_definitions(${COMPONENT_LIB} PRIVATE RETROLAB_APP_ID="tactility.retrolab.nes")
set_source_files_properties(${NOFRENDO_SOURCES} PROPERTIES COMPILE_FLAGS "-O3 -fjump-tables -fomit-frame-pointer -fbuiltin -funroll-loops -w -Wno-error")
retrolab_finalize_target(${COMPONENT_LIB})
