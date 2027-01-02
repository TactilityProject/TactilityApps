include("$ENV{TACTILITY_SDK_PATH}/TactilitySDK.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/../../common/RetroLab.cmake")

file(GLOB_RECURSE APP_SOURCES Source/*.cpp)
set(ESPECTRUM_Z80 "${RETROLAB_THIRD_PARTY_DIR}/espectrum")
set(Z80_SOURCE "${ESPECTRUM_Z80}/src/Z80_JLS.cpp")
find_package(Python3 COMPONENTS Interpreter REQUIRED)
set(OPEN_SE_ROM_HEADER "${CMAKE_CURRENT_BINARY_DIR}/open_se_rom.h")
execute_process(
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_LIST_DIR}/Tools/embed_rom.py"
            "${CMAKE_CURRENT_LIST_DIR}/Resources/opense_48k.rom" "${OPEN_SE_ROM_HEADER}"
    RESULT_VARIABLE OPEN_SE_ROM_RESULT
)
if (NOT OPEN_SE_ROM_RESULT EQUAL 0)
    message(FATAL_ERROR "Failed to generate embedded OpenSE BASIC ROM header")
endif()

tactility_component_register(
    SRCS ${APP_SOURCES} "${Z80_SOURCE}" ${RETROLAB_GFX_SOURCES} ${RETROLAB_HAL_SOURCES}
    INCLUDE_DIRS "Source" "Source/compat" "${ESPECTRUM_Z80}/include" "${CMAKE_CURRENT_BINARY_DIR}" ${RETROLAB_INCLUDE_DIRS}
    REQUIRES TactilitySDK ${RETROLAB_REQUIRES}
)

if (NOT DEFINED COMPONENT_LIB)
    set(COMPONENT_LIB ${PROJECT_NAME})
endif()

target_compile_definitions(${COMPONENT_LIB} PRIVATE RETROLAB_APP_ID="tactility.retrolab.zx" RETROLAB_ZX_NO_IRAM_ATTR=1)
set_source_files_properties("${Z80_SOURCE}" PROPERTIES COMPILE_OPTIONS "-O3")
retrolab_finalize_target(${COMPONENT_LIB})
