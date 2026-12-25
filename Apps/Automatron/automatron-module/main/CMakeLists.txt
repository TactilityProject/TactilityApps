include("$ENV{TACTILITY_SDK_PATH}/TactilitySDK.cmake")

file(GLOB_RECURSE SOURCE_FILES Source/*.c*)

tactility_component_register(
    SRCS ${SOURCE_FILES}
    INCLUDE_DIRS ../../common
    REQUIRES lvgl-module lvgl-window-manager-module
)

# GNU unique symbols keep a POSIX build loaded after dlclose(), so a reinstalled binary would only run after a restart
if (NOT DEFINED COMPONENT_LIB AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    target_compile_options(${PROJECT_NAME} PRIVATE -fno-gnu-unique)
endif ()
