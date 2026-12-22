include("$ENV{TACTILITY_SDK_PATH}/TactilitySDK.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/../../common/RetroLab.cmake")

file(GLOB_RECURSE APP_SOURCES Source/*.cpp)

# pce-go (PC Engine / TurboGrafx-16), derived from HuExpress (GPL-2.0-or-later).
set(PCE_DIR "${RETROLAB_THIRD_PARTY_DIR}/pce-go")
set(PCE_SOURCES
    "Source/pce_core.c"
    "${PCE_DIR}/pce-go.c"
    "${PCE_DIR}/pce.c"
    "${PCE_DIR}/gfx.c"
    "${PCE_DIR}/psg.c"
    "${PCE_DIR}/h6280.c"
)

tactility_component_register(
    SRCS ${APP_SOURCES} ${PCE_SOURCES} ${RETROLAB_GFX_SOURCES} ${RETROLAB_HAL_SOURCES}
    INCLUDE_DIRS "Source" "${PCE_DIR}" ${RETROLAB_INCLUDE_DIRS}
    REQUIRES TactilitySDK ${RETROLAB_REQUIRES}
)

if (NOT DEFINED COMPONENT_LIB)
    set(COMPONENT_LIB ${PROJECT_NAME})
endif()

target_compile_definitions(${COMPONENT_LIB} PRIVATE RETROLAB_APP_ID="tactility.retrolab.pce")
set_source_files_properties(${PCE_SOURCES} PROPERTIES COMPILE_FLAGS "-std=gnu11 -O3 -fjump-tables -ftree-switch-conversion -fomit-frame-pointer -fbuiltin -w -Wno-error")
retrolab_finalize_target(${COMPONENT_LIB})
