#pragma once

// ESP-IDF APIs that the host (simulator/desktop) builds lack, mapped to the Tactility kernel or the C library.
// On ESP32 this only includes the ESP-IDF headers.

#include <tactility/freertos/freertos.h>
#include <tactility/freertos/task.h>
#include <tactility/concurrent/thread.h>
#include <tactility/memory.h>
#include <tactility/time.h>

#ifdef ESP_PLATFORM

#include <esp_heap_caps.h>
#include <esp_system.h>

#else

#include <cstdint>
#include <cstdlib>
#ifdef __APPLE__
#include <malloc/malloc.h>
#else
#include <malloc.h>
#endif

#ifndef tskNO_AFFINITY
#define tskNO_AFFINITY 0x7FFFFFFF
#endif

static inline size_t heap_caps_get_allocated_size(void* pointer) {
#ifdef __APPLE__
    return malloc_size(pointer);
#else
    return malloc_usable_size(pointer);
#endif
}

static inline int xPortGetCoreID() {
    return 0;
}

static inline void esp_restart() {
    std::exit(0);
}

#endif

namespace maps {

/**
 * The memory that the low-memory checks look at. On an ESP32 these are the PSRAM and internal RAM measurements of the
 * kernel. A host build has no such measurement (the kernel reports 0 for them, which would read as "out of memory"), so
 * there the free memory of the system counts, which is as large as the host can give.
 */
#ifdef ESP_PLATFORM
inline size_t externalFree() { return memory_external_free(); }
inline size_t externalLargestBlock() { return memory_external_largest_block(); }
inline size_t internalLargestBlock() { return memory_heap_largest_block(); }
#else
/** Capped, so sizes derived from it stay within 32 bits */
inline size_t hostFree() {
    constexpr size_t CAP = 1u << 30;
    const size_t free = memory_heap_free();
    return free < CAP ? free : CAP;
}
inline size_t externalFree() { return hostFree(); }
inline size_t externalLargestBlock() { return hostFree(); }
inline size_t internalLargestBlock() { return hostFree(); }
#endif

} // namespace maps
