include("$ENV{TACTILITY_SDK_PATH}/TactilitySDK.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/../../common/RetroLab.cmake")

file(GLOB_RECURSE APP_SOURCES Source/*.c*)

tactility_component_register(
    SRCS ${APP_SOURCES} ${RETROLAB_GFX_SOURCES}
        "${RETROLAB_COMMON_DIR}/Source/tactility/hal_rotation.cpp"
        "${RETROLAB_COMMON_DIR}/Source/tactility/settings.cpp"
    INCLUDE_DIRS "Source" ${RETROLAB_INCLUDE_DIRS}
    REQUIRES TactilitySDK ${RETROLAB_REQUIRES}
)

if (NOT DEFINED COMPONENT_LIB)
    set(COMPONENT_LIB ${PROJECT_NAME})
endif()

target_compile_definitions(${COMPONENT_LIB} PRIVATE RETROLAB_APP_ID="tactility.retrolab.launcher")
retrolab_finalize_target(${COMPONENT_LIB})
