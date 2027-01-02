// SPDX-License-Identifier: GPL-3.0-or-later
#include "Worker.h"

namespace mastodon {
namespace {

#ifdef ESP_PLATFORM
constexpr size_t STACK_SIZE = 16 * 1024;
#else
constexpr size_t STACK_SIZE = 64 * 1024;
#endif

}

Worker::~Worker() {
    cancel();
}

void Worker::init(TaskEventGroup* group, uint32_t bit) {
    eventGroup = group;
    eventBit = bit;
}

bool Worker::start(Job newJob) {
    if (thread != nullptr) return false;
    job = std::move(newJob);
    result = {};
    done = false;
    http.reset(tt::newObject<Http>());
    if (http != nullptr && http->valid()) {
        thread = thread_alloc_full("mastodon_http", STACK_SIZE, threadMain, this, tskNO_AFFINITY);
        if (thread != nullptr && thread_start(thread) == ERROR_NONE) return true;
        if (thread != nullptr) thread_free(thread);
        thread = nullptr;
    }
    http.reset();
    job = {};
    return false;
}

int32_t Worker::threadMain(void* context) {
    auto* worker = static_cast<Worker*>(context);
    worker->result = execute(*worker->http, worker->job);
    worker->done = true;
    task_event_group_signal(worker->eventGroup, worker->eventBit);
    return 0;
}

void Worker::join() {
    if (thread != nullptr) {
        thread_join(thread, portMAX_DELAY, pdMS_TO_TICKS(20));
        thread_free(thread);
        thread = nullptr;
    }
    http.reset();
    // The job holds the credentials and any draft: don't keep them longer than needed
    job = {};
}

void Worker::cancel() {
    if (http) http->cancel();
    join();
    result = {};
    done = false;
}

ApiResult Worker::finish() {
    join();
    done = false;
    ApiResult finished = std::move(result);
    result = {};
    return finished;
}

}
