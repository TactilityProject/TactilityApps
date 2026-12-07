// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <tactility/freertos/freertos.h>
#include <tactility/freertos/semphr.h>
#include <tactility/freertos/task.h>
#include <tactility/concurrent/thread.h>

#include <cstdint>

namespace maps {

/**
 * Runs the search engine's work on its own task with a large stack in PSRAM (M6). The engine reads 4 KB key pages and
 * name groups into stack buffers; the map task has only a few KB of stack left (it overflowed on the T-Deck). The map
 * waits for each job, so it behaves as a direct call. Started on the first search, stopped when the app ends.
 */
class SearchTask {
public:
    using Job = void (*)(void* context);

    ~SearchTask() { stop(); }
    bool start();
    void stop();
    /** Runs job(context) on the task and waits for it. False when the task could not start. */
    bool run(Job job, void* context);
    /** The least stack the task has had left, in bytes (for the log). */
    uint32_t stackLeft() const { return task != nullptr ? thread_get_stack_space(task) : 0; }

    /** For the stack measurements of the debug script. */
    TaskHandle_t taskHandle() const { return task != nullptr ? thread_get_task_handle(task) : nullptr; }

private:
    static int32_t taskMain(void* context);

    Thread* task = nullptr;
    SemaphoreHandle_t wake = nullptr;
    SemaphoreHandle_t done = nullptr;
    Job pending = nullptr;
    void* pendingContext = nullptr;
    bool quit = false;
};

} // namespace maps
