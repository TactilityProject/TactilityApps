include("$ENV{TACTILITY_SDK_PATH}/TactilitySDK.cmake")

file(GLOB_RECURSE SOURCE_FILES Source/*.c*)
set(L10N_DIR ../../../Libraries/AppLocalisation)

tactility_component_register(
    SRCS ${SOURCE_FILES} ${L10N_DIR}/Source/AppLocalisation.c
    INCLUDE_DIRS $ENV{TACTILITY_SDK_PATH}/Libraries/minmea/include $ENV{TACTILITY_SDK_PATH}/Modules/gps-module/include $ENV{TACTILITY_SDK_PATH}/Modules/location-module/include $ENV{TACTILITY_SDK_PATH}/Libraries/TactilityFreeRtos/Include ${L10N_DIR}/Include $ENV{TACTILITY_SDK_PATH}/Modules/localisation-module/include
    REQUIRES gps-module location-module localisation-module lvgl-module lvgl-window-manager-module
)
