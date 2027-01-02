// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "Api.h"

#include <tactility/Memory.hpp>
#include <tactility/concurrent/task_event_group.h>
#include <tactility/concurrent/thread.h>

#include <atomic>
#include <memory>

namespace mastodon {

/** Releases an Http allocated with tt::newObject() */
struct HttpDeleter {
    void operator()(Http* http) const { tt::deleteObject(http); }
};

/**
 * Runs one request at a time on a task of its own, and signals the event bit when it is done.
 * All functions belong on the app task. None of them may be called with the LVGL lock held: cancel() and finish()
 * wait for the task.
 */
class Worker {
public:
    ~Worker();

    void init(TaskEventGroup* group, uint32_t bit);
    /** @return false when a request is still running, or there is no memory for a new one */
    bool start(Job newJob);
    /** Stops the request within about 200 ms and drops its result */
    void cancel();
    bool isBusy() const { return thread != nullptr; }
    bool isDone() const { return done.load(); }
    /** Waits for the task. Call when isDone(). */
    ApiResult finish();

private:
    TaskEventGroup* eventGroup = nullptr;
    uint32_t eventBit = 0;
    Thread* thread = nullptr;
    std::unique_ptr<Http, HttpDeleter> http;
    Job job;
    ApiResult result;
    std::atomic<bool> done { false };

    static int32_t threadMain(void* context);
    void join();
};

}
