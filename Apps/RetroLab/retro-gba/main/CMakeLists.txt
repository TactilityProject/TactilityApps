include("$ENV{TACTILITY_SDK_PATH}/TactilitySDK.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/../../common/RetroLab.cmake")

file(GLOB_RECURSE APP_SOURCES Source/*.cpp)

if (IDF_TARGET STREQUAL "esp32s3")
    # The Xtensa JIT/cache path is not usable with Tactility's S3 app environment yet.
    # Keep a small placeholder so the package still carries the app entry, but the launcher
    # hides GBA on S3.
    tactility_component_register(
        SRCS "gba_unsupported.cpp"
        INCLUDE_DIRS "Source" ${RETROLAB_INCLUDE_DIRS}
        REQUIRES TactilitySDK ${RETROLAB_REQUIRES} lvgl-window-manager-module
    )
    if (NOT DEFINED COMPONENT_LIB)
        set(COMPONENT_LIB ${PROJECT_NAME})
    endif()
    target_compile_definitions(${COMPONENT_LIB} PRIVATE RETROLAB_APP_ID="tactility.retrolab.gba")
    retrolab_finalize_target(${COMPONENT_LIB})
    return()
endif()

# gpSP (GPL-2.0-or-later) with the RV32 JIT for ESP32-P4 and ESP32-S31, and ESP32-S3 Xtensa JIT,
# distributed as a GPL-3.0-or-later integration. See third_party/README.md.
set(GPSP_DIR "${RETROLAB_THIRD_PARTY_DIR}/gpsp")
set(GPSP_CORE_DIR "${GPSP_DIR}/core")

set(GPSP_CORE_SOURCES
    "${GPSP_CORE_DIR}/bios_data.S"
    "${GPSP_CORE_DIR}/cheats.c"
    "${GPSP_CORE_DIR}/cpu.cc"
    "${GPSP_CORE_DIR}/gba_cc_lut.c"
    "${GPSP_CORE_DIR}/gba_memory.c"
    "${GPSP_CORE_DIR}/gba_rom_scan.c"
    "${GPSP_CORE_DIR}/gbp.c"
    "${GPSP_CORE_DIR}/input.c"
    "${GPSP_CORE_DIR}/libretro/libretro.c"
    "${GPSP_CORE_DIR}/libretro/libretro-common/compat/compat_posix_string.c"
    "${GPSP_CORE_DIR}/libretro/libretro-common/compat/compat_strl.c"
    "${GPSP_CORE_DIR}/libretro/libretro-common/compat/fopen_utf8.c"
    "${GPSP_CORE_DIR}/libretro/libretro-common/encodings/encoding_utf.c"
    "${GPSP_CORE_DIR}/libretro/libretro-common/file/file_path.c"
    "${GPSP_CORE_DIR}/libretro/libretro-common/file/file_path_io.c"
    "${GPSP_CORE_DIR}/libretro/libretro-common/streams/file_stream.c"
    "${GPSP_CORE_DIR}/libretro/libretro-common/string/stdstring.c"
    "${GPSP_CORE_DIR}/libretro/libretro-common/time/rtime.c"
    "${GPSP_CORE_DIR}/libretro/libretro-common/vfs/vfs_implementation.c"
    "${GPSP_CORE_DIR}/main.c"
    "${GPSP_CORE_DIR}/memmap.c"
    "${GPSP_CORE_DIR}/rfu.c"
    "${GPSP_CORE_DIR}/savestate.c"
    "${GPSP_CORE_DIR}/serial.c"
    "${GPSP_CORE_DIR}/serial_proto.c"
    "${GPSP_CORE_DIR}/sound.c"
    "${GPSP_CORE_DIR}/video.cc"
)

set(GPSP_RISCV_SOURCES
    "${GPSP_CORE_DIR}/riscv/rv32_arm_alu.c"
    "${GPSP_CORE_DIR}/riscv/rv32_arm_branch.c"
    "${GPSP_CORE_DIR}/riscv/rv32_arm_mul.c"
    "${GPSP_CORE_DIR}/riscv/rv32_codegen.c"
    "${GPSP_CORE_DIR}/riscv/rv32_fallback.c"
    "${GPSP_CORE_DIR}/riscv/rv32_platform.c"
    "${GPSP_CORE_DIR}/riscv/rv32_stub.S"
    "${GPSP_CORE_DIR}/riscv/rv32_thumb_alu.c"
    "${GPSP_CORE_DIR}/riscv/rv32_arm_memory.c"
    "${GPSP_CORE_DIR}/riscv/rv32_arm_io.S"
    "${GPSP_CORE_DIR}/riscv/rv32_arm_palette.S"
    "${GPSP_CORE_DIR}/riscv/rv32_arm_system.c"
    "${GPSP_CORE_DIR}/riscv/rv32_block_emit.c"
    "${GPSP_CORE_DIR}/riscv/rv32_block_link.c"
    "${GPSP_CORE_DIR}/riscv/rv32_block_runtime.cc"
    "${GPSP_CORE_DIR}/riscv/rv32_interpreter_stub.S"
    "${GPSP_CORE_DIR}/riscv/rv32_ram_units.c"
    "${GPSP_CORE_DIR}/riscv/rv32_rom_load.S"
    "${GPSP_CORE_DIR}/riscv/rv32_thumb_memory.c"
    "${GPSP_CORE_DIR}/riscv/rv32_thumb_multi_ram.S"
    "${GPSP_CORE_DIR}/riscv/rv32_thumb_ram_helper.S"
    "${GPSP_CORE_DIR}/riscv/rv32_thumb_ram_store.S"
    "${GPSP_CORE_DIR}/riscv/rv32_flow_timing.c"
    "${GPSP_CORE_DIR}/riscv/rv32_arm_flow_alu.c"
    "${GPSP_CORE_DIR}/riscv/rv32_arm_flow_full.c"
    "${GPSP_CORE_DIR}/riscv/rv32_thumb_flow_full.c"
    "${GPSP_CORE_DIR}/riscv/rv32_thumb_exit_shared.S"
)

if (IDF_TARGET STREQUAL "esp32p4" OR IDF_TARGET STREQUAL "esp32s31")
    set(GPSP_RV32_JIT TRUE)
endif()

set(GPSP_DEFINES
    FRONTEND_SUPPORTS_RGB565
    HAVE_INTTYPES_H
    HAVE_STDINT_H
    HAVE_STRINGS_H
    INLINE=inline
    __LIBRETRO__
)

if (GPSP_RV32_JIT)
    list(APPEND APP_SOURCES "${CMAKE_CURRENT_LIST_DIR}/Source/gba_platform.c")
    list(APPEND GPSP_CORE_SOURCES "${GPSP_CORE_DIR}/cpu_threaded.c" ${GPSP_RISCV_SOURCES})
    list(APPEND GPSP_DEFINES
        GPSP_RV32_JIT=1
        ROM_BUFFER_SIZE=24
        GPSP_RV32_ROM_CACHE_KIB=2048
        GPSP_RV32_RAM_CACHE_KIB=2048
        GPSP_RV32_CODE_CHUNK_KIB=256
        # Keep the JIT on the base ISA + RVC. Upstream warns that some P4
        # boards trap on the newer Zba/Zbb/Zbs/Zcb extensions; these
        # instructions are not required for the RV32 JIT to function.
        GPSP_RV32_USE_ZBA=0
        GPSP_RV32_USE_ZBB=0
        GPSP_RV32_USE_ZBS=0
        GPSP_RV32_USE_RVC=1
        GPSP_RV32_USE_ZCB=0
    )
    # Profiling builds log where the frame time goes: RETROLAB_GBA_PROFILE=1 for the phases,
    # 2 to add hot code addresses and renderer details (which slow the core down).
    if (DEFINED ENV{RETROLAB_GBA_PROFILE})
        list(APPEND GPSP_CORE_SOURCES "${GPSP_CORE_DIR}/gpsp_benchmark_timing.c")
        list(APPEND GPSP_DEFINES GPSP_BENCHMARK=1 GPSP_BENCHMARK_PHASE_WORK=1)
        if ("$ENV{RETROLAB_GBA_PROFILE}" STREQUAL "2")
            list(APPEND GPSP_DEFINES GPSP_BENCHMARK_JIT_DETAIL=1 GPSP_BENCHMARK_VIDEO_DETAIL=1)
        endif()
    endif()
elseif (IDF_TARGET STREQUAL "esp32s3")
    # Tactility's S3 app ELF does not provide the exported cache/MMU services the JIT needs
    # (and executing PSRAM through the instruction-bus alias faults on the T-Deck). Keep the
    # Xtensa JIT sources in the vendored tree but build S3 interpreter-only for now.
    list(APPEND GPSP_DEFINES ROM_BUFFER_SIZE=4)
else()
    # Host builds use gpSP's plain interpreter for previews/smoke tests.
    list(APPEND GPSP_DEFINES ROM_BUFFER_SIZE=8)
endif()

set(GPSP_INCLUDE_DIRS
    "Source"
    "${GPSP_CORE_DIR}"
    "${GPSP_CORE_DIR}/include"
    "${GPSP_CORE_DIR}/libretro"
    "${GPSP_CORE_DIR}/libretro/libretro-common/include"
    ${RETROLAB_INCLUDE_DIRS}
)

set(GPSP_ALL_SOURCES ${APP_SOURCES} ${GPSP_CORE_SOURCES} ${RETROLAB_GFX_SOURCES} ${RETROLAB_HAL_SOURCES})

if (ESP_PLATFORM)
    idf_component_register(
        SRCS ${GPSP_ALL_SOURCES}
        INCLUDE_DIRS ${GPSP_INCLUDE_DIRS}
        REQUIRES TactilitySDK ${RETROLAB_REQUIRES}
        LDFRAGMENTS "${CMAKE_CURRENT_LIST_DIR}/gpsp_linker.lf"
    )
else()
    # For bios_data.S
    enable_language(ASM)
    tactility_component_register(
        SRCS ${GPSP_ALL_SOURCES}
        INCLUDE_DIRS ${GPSP_INCLUDE_DIRS}
        REQUIRES TactilitySDK ${RETROLAB_REQUIRES}
    )
endif()

if (NOT DEFINED COMPONENT_LIB)
    set(COMPONENT_LIB ${PROJECT_NAME})
endif()

target_compile_definitions(${COMPONENT_LIB} PRIVATE ${GPSP_DEFINES} RETROLAB_APP_ID="tactility.retrolab.gba")
target_compile_options(${COMPONENT_LIB} PRIVATE
    -O2
    -Wno-error
    $<$<COMPILE_LANGUAGE:ASM>:-Wa,-I${GPSP_CORE_DIR}>
)
set(GPSP_CXX_SOURCES
    "${GPSP_CORE_DIR}/cpu.cc"
    "${GPSP_CORE_DIR}/video.cc"
)
if (GPSP_RV32_JIT)
    list(APPEND GPSP_CXX_SOURCES "${GPSP_CORE_DIR}/riscv/rv32_block_runtime.cc")
endif()
set(GPSP_CXX_FLAGS "-std=c++11 -fno-exceptions -fno-rtti")
set_source_files_properties(${GPSP_CXX_SOURCES} PROPERTIES COMPILE_FLAGS "${GPSP_CXX_FLAGS}")
set_source_files_properties("${GPSP_CORE_DIR}/video.cc" PROPERTIES COMPILE_FLAGS "${GPSP_CXX_FLAGS} -O3")
if (IDF_TARGET STREQUAL "esp32s3")
    set_source_files_properties("${GPSP_CORE_DIR}/cpu.cc" PROPERTIES COMPILE_FLAGS "${GPSP_CXX_FLAGS} -fjump-tables")
endif()
retrolab_finalize_target(${COMPONENT_LIB})
if (GPSP_RV32_JIT)
    # The JIT is already native code, but the runtime helpers, memory paths and video/sound
    # renderers stay hot in C/C++; keep them optimized for heavy GBA titles.
    target_compile_options(${COMPONENT_LIB} PRIVATE -O3)
endif()
