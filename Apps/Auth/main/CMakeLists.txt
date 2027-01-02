include("$ENV{TACTILITY_SDK_PATH}/TactilitySDK.cmake")

file(GLOB SOURCE_FILES Source/*.cpp third_party/monocypher/*.c third_party/quirc/*.c)
set(L10N_DIR ../../../Libraries/AppLocalisation)
tactility_component_register(
    SRCS ${SOURCE_FILES} ${L10N_DIR}/Source/AppLocalisation.c
    INCLUDE_DIRS third_party/monocypher third_party/quirc ${L10N_DIR}/Include $ENV{TACTILITY_SDK_PATH}/Modules/localisation-module/include
    REQUIRES localisation-module lvgl-module lvgl-window-manager-module crypt-module http-module
)
