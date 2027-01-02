// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <http/client.h>
#include <tactility/concurrent/task_event_group.h>
#include <tactility/concurrent/thread.h>
#include <tactility/std/vector.hpp>

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>

namespace mastodon {

/** A picture to show, scaled down to fit the box */
struct PictureRequest {
    std::string url;
    uint32_t maxWidth = 0;
    uint32_t maxHeight = 0;
    bool avatar = false;

    bool matches(const PictureRequest& other) const {
        return url == other.url && maxWidth == other.maxWidth && maxHeight == other.maxHeight;
    }
};

enum class PixelFormat { Rgb565, Argb8888, Gray8 };

struct PictureResult {
    PictureRequest request;
    /** Owned by the receiver, freed with web::freeImageMemory(). nullptr when there is an error. */
    uint8_t* pixels = nullptr;
    uint32_t width = 0;
    uint32_t height = 0;
    PixelFormat format = PixelFormat::Rgb565;
    /** Why there is no picture, as text to show */
    const char* error = nullptr;
};

/** The size of a picture scaled down to fit a box, in its own shape */
void fitPicture(uint32_t width, uint32_t height, uint32_t maxWidth, uint32_t maxHeight, uint32_t& outWidth,
                uint32_t& outHeight);

/**
 * Downloads and decodes pictures on a task of its own, one batch at a time. The event bit is signalled for every
 * photo and at the end of the batch, so that a batch of avatars arrives in one update.
 * All functions belong on the app task. cancel() and finish() wait for the task and are called without the LVGL lock.
 */
class MediaLoader {
public:
    ~MediaLoader();

    void init(TaskEventGroup* group, uint32_t bit, bool blackAndWhite);
    bool start(tt::std::vector<PictureRequest> requests);
    bool isRunning() const { return thread != nullptr; }
    bool isDone() const { return done.load(); }
    /** The requests of the running batch */
    const tt::std::vector<PictureRequest>& requests() const { return batch; }
    /** The results that are ready */
    tt::std::vector<PictureResult> take();
    /** Waits for the task. Call when isDone(). Results stay until take(). */
    void finish();
    /** Stops the batch and drops its results */
    void cancel();

private:
    TaskEventGroup* eventGroup = nullptr;
    uint32_t eventBit = 0;
    bool blackAndWhite = false;
    Thread* thread = nullptr;
    HttpClient* client = nullptr;
    tt::std::vector<PictureRequest> batch;
    std::mutex mutex;
    tt::std::vector<PictureResult> results;
    std::atomic<bool> done { false };
    std::atomic<bool> cancelled { false };

    static int32_t threadMain(void* context);
    PictureResult load(const PictureRequest& request);
    void join();
};

}
