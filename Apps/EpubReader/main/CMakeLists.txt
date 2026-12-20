include("$ENV{TACTILITY_SDK_PATH}/TactilitySDK.cmake")

file(GLOB_RECURSE SOURCE_FILES Source/*.c*)
set(L10N_DIR ../../../Libraries/AppLocalisation)

tactility_component_register(
    SRCS ${SOURCE_FILES} ${L10N_DIR}/Source/AppLocalisation.c
    REQUIRES miniz-module localisation-module lvgl-module lvgl-window-manager-module
    INCLUDE_DIRS ${L10N_DIR}/Include $ENV{TACTILITY_SDK_PATH}/Modules/localisation-module/include
)
# miniz comes from miniz-module. Its header must come before the older one of esp_rom, which every ESP-IDF component gets,
# and the SDK doesn't add the include directory for apps.
target_include_directories(${COMPONENT_LIB} BEFORE PRIVATE $ENV{TACTILITY_SDK_PATH}/Modules/miniz-module/include)
