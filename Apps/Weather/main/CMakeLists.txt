include("$ENV{TACTILITY_SDK_PATH}/TactilitySDK.cmake")

# The SDK path uses backslashes on Windows; a CMake list argument would read "\U"
# in it as an escape, so convert it first.
file(TO_CMAKE_PATH "$ENV{TACTILITY_SDK_PATH}" TACTILITY_SDK_INCLUDE_PATH)

file(GLOB_RECURSE SOURCE_FILES Source/*.c*)
set(L10N_DIR ../../../Libraries/AppLocalisation)

tactility_component_register(
    SRCS ${SOURCE_FILES} ${L10N_DIR}/Source/AppLocalisation.c
    INCLUDE_DIRS ${L10N_DIR}/Include ${TACTILITY_SDK_INCLUDE_PATH}/Modules/localisation-module/include
    REQUIRES http-module json-stream-module localisation-module lvgl-module lvgl-window-manager-module location-module
)
