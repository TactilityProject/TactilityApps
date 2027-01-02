include("$ENV{TACTILITY_SDK_PATH}/TactilitySDK.cmake")

file(GLOB_RECURSE SOURCE_FILES Source/*.cpp third_party/webimage/*.cpp)
set(L10N_DIR ../../../Libraries/AppLocalisation)
tactility_component_register(
    SRCS ${SOURCE_FILES} ${L10N_DIR}/Source/AppLocalisation.c
    # The simulator SDK doesn't add the json-stream-module and localisation-module headers by itself
    INCLUDE_DIRS third_party/webimage ${L10N_DIR}/Include $ENV{TACTILITY_SDK_PATH}/Modules/localisation-module/include
                 "$ENV{TACTILITY_SDK_PATH}/Modules/json-stream-module/include"
    REQUIRES http-module json-stream-module localisation-module crypt-module lvgl-module lvgl-window-manager-module
)
