// SPDX-License-Identifier: GPL-3.0-only
/* ESP32-P4 executable-memory services for the gpSP RV32 JIT. */
#include <sdkconfig.h>

#if defined(ESP_PLATFORM) && defined(CONFIG_IDF_TARGET_ESP32P4)
#include <retrolab/hal.h>

#include "gpsp_rv32_platform.h"

#include <esp_cache.h>
#include <esp_heap_caps.h>

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>

#if CONFIG_ESP_SYSTEM_PMP_IDRAM_SPLIT && CONFIG_SPIRAM_XIP_FROM_PSRAM && CONFIG_SPIRAM_PRE_CONFIGURE_MEMORY_PROTECTION
#error "gpSP JIT requires executable PSRAM: disable SPIRAM_PRE_CONFIGURE_MEMORY_PROTECTION for this app"
#endif

static void *execAlloc(size_t alignment, size_t size) {
    if (alignment < 256) {
        alignment = 256;
    }
    return heap_caps_aligned_alloc(alignment, size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}

static void execFree(void *code) {
    heap_caps_free(code);
}

static bool publishCode(void *code, size_t size) {
    if (code == NULL || size > UINTPTR_MAX - (uintptr_t)code) {
        return false;
    }
    if (size == 0) {
        return true;
    }
    const uintptr_t start = (uintptr_t)code & ~(uintptr_t)63;
    const uintptr_t end = ((uintptr_t)code + size + 63) & ~(uintptr_t)63;
    // Invalidating covers the instruction caches too, so one call does both steps.
    if (esp_cache_msync((void *)start, end - start,
                        ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_TYPE_DATA | ESP_CACHE_MSYNC_FLAG_INVALIDATE) != ESP_OK) {
        return false;
    }
    __asm__ volatile("fence.i" ::: "memory");
    return true;
}

#if defined(GPSP_BENCHMARK)
uint32_t gPublishCycles;
uint32_t gPublishCalls;

static bool execPublish(void *code, size_t size) {
    uint32_t start;
    uint32_t end;
    __asm__ volatile("rdcycle %0" : "=r"(start));
    const bool published = publishCode(code, size);
    __asm__ volatile("rdcycle %0" : "=r"(end));
    gPublishCycles += end - start;
    gPublishCalls++;
    return published;
}
#else
#define execPublish publishCode
#endif

static void vlog(gpsp_rv32_log_level level, const char *tag, const char *format, va_list args) {
    char message[256];
    vsnprintf(message, sizeof(message), format, args);
    rg_hal_log(level == GPSP_RV32_LOG_WARN ? RG_LOG_WARN : RG_LOG_INFO, "%s: %s", tag, message);
}

const struct gpsp_rv32_platform_ops retrolab_gpsp_platform = {
    .exec_alloc = execAlloc,
    .exec_free = execFree,
    .exec_publish = execPublish,
    .vlog = vlog,
};
#endif
