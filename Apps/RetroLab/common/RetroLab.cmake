# Shared source/include lists for Tactility apps built on the RetroLab HAL.
# Included from each binary's main/CMakeLists.txt (after TactilitySDK.cmake).
#
# Everything is compiled into the app binary: Tactility app packages cannot share a dynamic
# library between binaries, so the HAL and Gfx sources are listed per binary while their source
# lives once in Apps/RetroLab/common/ and Libraries/Gfx/ (upstream, unmodified).

get_filename_component(RETROLAB_COMMON_DIR "${CMAKE_CURRENT_LIST_DIR}" ABSOLUTE)
get_filename_component(RETROLAB_REPO_ROOT "${RETROLAB_COMMON_DIR}/../../.." ABSOLUTE)
set(RETROLAB_APP_DIR "${RETROLAB_COMMON_DIR}/..")
set(RETROLAB_THIRD_PARTY_DIR "${RETROLAB_APP_DIR}/third_party")

set(RETROLAB_GFX_DIR "${RETROLAB_REPO_ROOT}/Libraries/Gfx")
file(GLOB RETROLAB_GFX_SOURCES "${RETROLAB_GFX_DIR}/Source/*.c*")

set(RETROLAB_HAL_SOURCES
    "${RETROLAB_COMMON_DIR}/Source/tactility/hal_tactility.cpp"
    "${RETROLAB_COMMON_DIR}/Source/tactility/hal_audio.cpp"
    "${RETROLAB_COMMON_DIR}/Source/tactility/hal_input.cpp"
    "${RETROLAB_COMMON_DIR}/Source/tactility/hal_overlay.cpp"
    "${RETROLAB_COMMON_DIR}/Source/tactility/hal_rotation.cpp"
    "${RETROLAB_COMMON_DIR}/Source/tactility/hal_present_fallback.cpp"
    "${RETROLAB_COMMON_DIR}/Source/tactility/hal_present_direct.cpp"
    "${RETROLAB_COMMON_DIR}/Source/tactility/hal_present_hwfb.cpp"
    "${RETROLAB_COMMON_DIR}/Source/tactility/menu.cpp"
    "${RETROLAB_COMMON_DIR}/Source/tactility/settings.cpp"
)

set(RETROLAB_INCLUDE_DIRS
    "${RETROLAB_COMMON_DIR}/Include"
    "${RETROLAB_GFX_DIR}/Include"
)

# Gfx needs graphics-module for PixelBuffer and the PPA/cache components on P4/S31. The
# components are harmless on the simulator, matching the other direct-display apps.
set(RETROLAB_REQUIRES
    graphics-module
    lvgl-module
    esp_driver_ppa
    esp_mm
)

function(retrolab_finalize_target target)
    if (CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(${target} PRIVATE -O2)
    endif()
    if (CMAKE_SYSTEM_NAME STREQUAL "Darwin")
        target_link_options(${target} PRIVATE -Wl,-undefined,dynamic_lookup)
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_FILE:${target}>
                    ${CMAKE_BINARY_DIR}/lib${target}.so
            COMMENT "Publishing lib${target}.so for the posix app loader"
        )
    endif()
endfunction()
