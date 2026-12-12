include("$ENV{TACTILITY_SDK_PATH}/TactilitySDK.cmake")

file(GLOB_RECURSE SOURCE_FILES Source/*.c*)
set(L10N_DIR ../../../Libraries/AppLocalisation)

# Only the parts of Lexbor that HTML parsing needs
set(LEXBOR_SOURCE ${CMAKE_CURRENT_LIST_DIR}/../../../Libraries/Lexbor/source)
if (NOT EXISTS ${LEXBOR_SOURCE}/lexbor)
    message(FATAL_ERROR "Lexbor is missing: run git submodule update --init Libraries/Lexbor")
endif ()
file(GLOB_RECURSE LEXBOR_FILES
    ${LEXBOR_SOURCE}/lexbor/core/*.c
    ${LEXBOR_SOURCE}/lexbor/dom/*.c
    ${LEXBOR_SOURCE}/lexbor/html/*.c
    ${LEXBOR_SOURCE}/lexbor/tag/*.c
    ${LEXBOR_SOURCE}/lexbor/ns/*.c
)
list(APPEND LEXBOR_FILES ${LEXBOR_SOURCE}/lexbor/ports/posix/lexbor/core/memory.c)
tactility_component_register(
    SRCS ${SOURCE_FILES} ${LEXBOR_FILES} ${L10N_DIR}/Source/AppLocalisation.c
    INCLUDE_DIRS Source/core ${LEXBOR_SOURCE} ${L10N_DIR}/Include $ENV{TACTILITY_SDK_PATH}/Modules/localisation-module/include
    REQUIRES http-module binfont-module localisation-module lvgl-module lvgl-window-manager-module
)

# The warnings of Lexbor aren't ours to fix. Not possible while ESP-IDF only collects requirements.
if (NOT CMAKE_SCRIPT_MODE_FILE)
    set_source_files_properties(${LEXBOR_FILES} PROPERTIES COMPILE_OPTIONS "-w")
endif ()

# No exports from the app: LXB_API would otherwise force default visibility
if (DEFINED COMPONENT_LIB)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE LEXBOR_STATIC)
else ()
    target_compile_definitions(${PROJECT_NAME} PRIVATE LEXBOR_STATIC)
endif ()

# On PC: "unique" symbols would pin the library in the simulator after the app closes, so that a newly installed
# build would only be loaded after restarting the simulator. ESP32 builds define COMPONENT_LIB, the PC build doesn't.
if (NOT DEFINED COMPONENT_LIB)
    target_compile_options(${PROJECT_NAME} PRIVATE -fno-gnu-unique)
endif ()
