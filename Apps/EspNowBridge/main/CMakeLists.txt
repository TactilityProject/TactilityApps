include("$ENV{TACTILITY_SDK_PATH}/TactilitySDK.cmake")

file(GLOB_RECURSE SOURCE_FILES Source/*.c*)
set(L10N_DIR ../../../Libraries/AppLocalisation)

tactility_component_register(
    SRCS ${SOURCE_FILES} ${L10N_DIR}/Source/AppLocalisation.c
    REQUIRES bootloader_support esp_app_format localisation-module lvgl-module lvgl-window-manager-module
    INCLUDE_DIRS ${L10N_DIR}/Include $ENV{TACTILITY_SDK_PATH}/Modules/localisation-module/include
)
