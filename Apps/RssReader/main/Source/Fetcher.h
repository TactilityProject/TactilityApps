#pragma once

#include "core/Feed.h"

#include <http/client.h>
#include <tactility/concurrent/task_event_group.h>
#include <tactility/concurrent/thread.h>

#include <atomic>
#include <string>
#include <vector>

struct FetchRequest {
    uint32_t sourceId = 0;
    std::string url;
};

struct FetchResult {
    uint32_t sourceId = 0;
    /** Empty on success */
    std::string error;
    std::string title;
    std::vector<rss::Item> items;
};

/** Downloads feeds one after another on a task of its own. All functions belong on the app task. */
class Fetcher {
public:
    void init(TaskEventGroup* group, uint32_t bit);

    /** Cancels what is running. Don't call with the LVGL lock held, as it waits for the task. */
    void start(std::vector<FetchRequest> newRequests);
    void cancel();

    /** True until finish() */
    bool isBusy() const { return thread != nullptr; }
    bool isDone() const { return done; }
    /** Feeds that are finished */
    size_t getCompleted() const { return completed; }
    size_t getTotal() const { return requests.size(); }
    /** Waits for the task. Call when isDone(). */
    std::vector<FetchResult> finish();

private:
    TaskEventGroup* eventGroup = nullptr;
    uint32_t eventBit = 0;
    Thread* thread = nullptr;
    std::vector<FetchRequest> requests;
    std::vector<FetchResult> results;
    std::atomic<bool> done { false };
    std::atomic<bool> cancelled { false };
    std::atomic<size_t> completed { 0 };
    /** Lives from start() until finish(), so that cancel() can reach it */
    HttpClient* client = nullptr;

    static int32_t threadMain(void* context);
    void fetch(const FetchRequest& request, FetchResult& result);
    void join();
};
