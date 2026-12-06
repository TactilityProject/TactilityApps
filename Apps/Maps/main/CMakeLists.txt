include("$ENV{TACTILITY_SDK_PATH}/TactilitySDK.cmake")

file(GLOB_RECURSE SOURCE_FILES Source/*.c*)
tactility_component_register(
    SRCS ${SOURCE_FILES}
    REQUIRES graphics-module binfont-module location-module http-module miniz-module esp_driver_ppa
)
# ESP-IDF sets COMPONENT_LIB; host (linux/macOS) builds name the library after the project.
if (NOT DEFINED COMPONENT_LIB)
    set(COMPONENT_LIB ${PROJECT_NAME})
endif ()
# The host SDK target doesn't list these modules' include dirs (ESP-IDF resolves them through REQUIRES)
if (NOT ESP_PLATFORM)
    target_include_directories(${COMPONENT_LIB} PRIVATE
        $ENV{TACTILITY_SDK_PATH}/Modules/graphics-module/include
        $ENV{TACTILITY_SDK_PATH}/Modules/location-module/include)
endif ()
# miniz comes from miniz-module on every platform. On ESP32 its header must come before the older one of esp_rom,
# which every ESP-IDF component gets, and the SDK no longer adds the include directory for apps.
target_include_directories(${COMPONENT_LIB} BEFORE PRIVATE $ENV{TACTILITY_SDK_PATH}/Modules/miniz-module/include)
target_compile_options(${COMPONENT_LIB} PRIVATE -O2 -Wno-format-truncation)
# The search index must match the PC's byte for byte (M6): no fused multiply-add in its float maths (MSVC on the PC
# does not fuse; GCC would, and one house at the 50 m limit then went to another street)
file(GLOB SEARCH_SOURCES Source/search/*.cpp)
set_source_files_properties(${SEARCH_SOURCES} PROPERTIES COMPILE_OPTIONS "-ffp-contract=off")
