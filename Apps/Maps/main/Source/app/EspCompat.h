#pragma once

// ESP-IDF APIs that the host (simulator/desktop) builds lack, mapped to the Tactility kernel or the C library.
// On ESP32 this only includes the ESP-IDF headers.

#include <tactility/freertos/freertos.h>
#include <tactility/freertos/task.h>
#include <tactility/concurrent/thread.h>
#include <tactility/time.h>

#ifdef ESP_PLATFORM

#include <esp_heap_caps.h>
#include <esp_system.h>

#else

#include <cstdint>
#include <cstdlib>
#include <malloc.h>

#ifndef tskNO_AFFINITY
#define tskNO_AFFINITY 0x7FFFFFFF
#endif

static inline size_t heap_caps_get_allocated_size(void* pointer) {
    return malloc_usable_size(pointer);
}

static inline int xPortGetCoreID() {
    return 0;
}

static inline void esp_restart() {
    std::exit(0);
}

#endif
