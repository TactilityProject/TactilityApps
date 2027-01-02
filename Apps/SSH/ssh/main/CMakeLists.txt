# SPDX-License-Identifier: GPL-3.0-or-later
include("$ENV{TACTILITY_SDK_PATH}/TactilitySDK.cmake")

set(PLATFORM_REQUIRES "")
if (ESP_PLATFORM)
    # Socket and DNS headers. The functions are exported by http-module.
    set(PLATFORM_REQUIRES lwip)
endif()

file(GLOB SOURCE_FILES Source/*.c* ../../shared/*.c* ../../shared/third_party/monocypher/*.c)
tactility_component_register(SRCS ${SOURCE_FILES} INCLUDE_DIRS ../../shared ../../shared/third_party/monocypher REQUIRES http-module crypt-module PRIV_REQUIRES ${PLATFORM_REQUIRES})
