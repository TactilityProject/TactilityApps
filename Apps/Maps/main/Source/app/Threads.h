#pragma once

#include <tactility/concurrent/thread.h>

namespace maps {

using ThreadMain = int32_t (*)(void* context);

/**
 * Creates and starts a thread. A stack in external memory (PSRAM) keeps internal RAM free, but that thread must not
 * touch flash or the SD card itself. The priority is the FreeRTOS one. Returns nullptr when it could not start.
 */
inline Thread* startThread(const char* name, size_t stackBytes, ThreadMain function, void* context, int priority, BaseType_t affinity, bool externalStack) {
    Thread* thread = thread_alloc_full(name, stackBytes, function, context, affinity);
    if (thread == nullptr) {
        return nullptr;
    }
    // The simulator has fewer priority levels than an ESP32 (configMAX_PRIORITIES 10): a higher one asserts there
    constexpr int maxPriority = static_cast<int>(configMAX_PRIORITIES) - 1;
    thread_set_priority(thread, static_cast<ThreadPriority>(priority > maxPriority ? maxPriority : priority));
    thread_set_stack_external(thread, externalStack);
    if (thread_start(thread) != ERROR_NONE) {
        thread_free(thread);
        return nullptr;
    }
    return thread;
}

/** Waits until the thread's main function returned, then frees it. A thread cannot free its own external stack. */
inline void joinThread(Thread* thread) {
    thread_join(thread, portMAX_DELAY, 5);
    thread_free(thread);
}

} // namespace maps
