// SPDX-License-Identifier: GPL-3.0-or-later
#include "MediaLoader.h"
#include "Dither.h"

#include <AppLocalisation.h>
#include <Image.h>

#include <cstdlib>

namespace mastodon {
namespace {

#ifdef ESP_PLATFORM
constexpr size_t STACK_SIZE = 24 * 1024;
constexpr uint64_t MAX_DECODE_MEMORY = 4 * 1024 * 1024;
#else
constexpr size_t STACK_SIZE = 128 * 1024;
constexpr uint64_t MAX_DECODE_MEMORY = 64 * 1024 * 1024;
#endif
constexpr size_t MAX_FILE_SIZE = 2 * 1024 * 1024;

constexpr const char* NETWORK_ERROR = tr_noop("Couldn't download this picture");
constexpr const char* FORMAT_ERROR = tr_noop("This picture's format isn't supported");
constexpr const char* DECODE_ERROR = tr_noop("Couldn't decode this picture");
constexpr const char* SIZE_ERROR = tr_noop("This picture is too large for this device");

/** A growing buffer in external memory */
struct File {
    uint8_t* data = nullptr;
    size_t size = 0;
    size_t capacity = 0;

    ~File() { web::freeImageMemory(data); }

    bool add(const uint8_t* bytes, size_t count) {
        if (size + count > capacity) {
            size_t grown = capacity == 0 ? 32 * 1024 : capacity * 2;
            while (grown < size + count) grown *= 2;
            auto* larger = static_cast<uint8_t*>(web::allocImageMemory(grown));
            if (larger == nullptr) return false;
            if (size > 0) std::copy(data, data + size, larger);
            web::freeImageMemory(data);
            data = larger;
            capacity = grown;
        }
        std::copy(bytes, bytes + count, data + size);
        size += count;
        return true;
    }
};

const char* download(HttpClient* client, const std::string& url, File& file) {
    if (http_client_open(client, url.c_str()) != ERROR_NONE) {
        http_client_close(client);
        return NETWORK_ERROR;
    }
    const char* error = nullptr;
    if (http_client_get_status_code(client) != 200) {
        error = NETWORK_ERROR;
    } else if (http_client_get_content_length(client) > static_cast<int64_t>(MAX_FILE_SIZE)) {
        error = SIZE_ERROR;
    } else {
        uint8_t buffer[1024];
        int count = 0;
        while ((count = http_client_read(client, buffer, sizeof(buffer))) > 0) {
            if (file.size + static_cast<size_t>(count) > MAX_FILE_SIZE || !file.add(buffer, static_cast<size_t>(count))) {
                error = SIZE_ERROR;
                break;
            }
        }
        if (error == nullptr && (count < 0 || file.size == 0)) error = NETWORK_ERROR;
    }
    http_client_close(client);
    return error;
}

}

void fitPicture(uint32_t width, uint32_t height, uint32_t maxWidth, uint32_t maxHeight, uint32_t& outWidth,
                uint32_t& outHeight) {
    uint64_t scaledWidth = width;
    uint64_t scaledHeight = height;
    if (scaledWidth > maxWidth) {
        scaledHeight = scaledHeight * maxWidth / scaledWidth;
        scaledWidth = maxWidth;
    }
    if (scaledHeight > maxHeight) {
        scaledWidth = scaledWidth * maxHeight / scaledHeight;
        scaledHeight = maxHeight;
    }
    outWidth = scaledWidth > 0 ? static_cast<uint32_t>(scaledWidth) : 1;
    outHeight = scaledHeight > 0 ? static_cast<uint32_t>(scaledHeight) : 1;
}

MediaLoader::~MediaLoader() {
    cancel();
}

void MediaLoader::init(TaskEventGroup* group, uint32_t bit, bool dither) {
    eventGroup = group;
    eventBit = bit;
    blackAndWhite = dither;
}

bool MediaLoader::start(tt::std::vector<PictureRequest> requests) {
    if (thread != nullptr) return false;
    batch = std::move(requests);
    done = false;
    cancelled = false;
    client = http_client_alloc();
    if (client != nullptr) {
        http_client_set_max_redirects(client, 3);
        http_client_set_header(client, "Accept", "image/png,image/jpeg,*/*;q=0.1");
        http_client_set_header(client, "User-Agent", "Tactility Mastodon");
        thread = thread_alloc_full("mastodon_media", STACK_SIZE, threadMain, this, tskNO_AFFINITY);
        if (thread != nullptr && thread_start(thread) == ERROR_NONE) return true;
        if (thread != nullptr) thread_free(thread);
        thread = nullptr;
    }
    http_client_free(client);
    client = nullptr;
    // Every request gets an answer, so that none is asked for again and again
    std::lock_guard<std::mutex> lock(mutex);
    for (auto& request : batch) {
        PictureResult result;
        result.request = std::move(request);
        result.error = SIZE_ERROR;
        results.push_back(std::move(result));
    }
    batch.clear();
    task_event_group_signal(eventGroup, eventBit);
    return false;
}

PictureResult MediaLoader::load(const PictureRequest& request) {
    PictureResult result;
    result.request = request;
    File file;
    result.error = download(client, request.url, file);
    if (result.error != nullptr) return result;

    const web::ImageInfo info = web::readImageInfo(file.data, file.size);
    if (info.type == web::ImageType::Unknown) {
        result.error = FORMAT_ERROR;
        return result;
    }
    const uint64_t needed = web::decodeMemory(info);
    if (needed == 0 || needed > MAX_DECODE_MEMORY) {
        result.error = SIZE_ERROR;
        return result;
    }
    uint32_t width = 0;
    uint32_t height = 0;
    fitPicture(info.width, info.height, request.maxWidth, request.maxHeight, width, height);
    web::Bitmap bitmap;
    if (!web::decodeImage(file.data, file.size, width, height, bitmap)) {
        result.error = DECODE_ERROR;
        return result;
    }
    result.width = width;
    result.height = height;
    if (!blackAndWhite) {
        result.pixels = bitmap.pixels;
        result.format = bitmap.alpha ? PixelFormat::Argb8888 : PixelFormat::Rgb565;
        return result;
    }
    auto* gray = static_cast<uint8_t*>(web::allocImageMemory(static_cast<size_t>(width) * height));
    if (gray != nullptr && ditherToBlackAndWhite(bitmap.pixels, width, height, bitmap.alpha, gray)) {
        result.pixels = gray;
        result.format = PixelFormat::Gray8;
    } else {
        web::freeImageMemory(gray);
        result.error = SIZE_ERROR;
    }
    web::freeImageMemory(bitmap.pixels);
    return result;
}

int32_t MediaLoader::threadMain(void* context) {
    auto* loader = static_cast<MediaLoader*>(context);
    for (const auto& request : loader->batch) {
        if (loader->cancelled.load()) break;
        PictureResult result = loader->load(request);
        {
            std::lock_guard<std::mutex> lock(loader->mutex);
            loader->results.push_back(std::move(result));
        }
        if (!request.avatar) task_event_group_signal(loader->eventGroup, loader->eventBit);
    }
    loader->done = true;
    task_event_group_signal(loader->eventGroup, loader->eventBit);
    return 0;
}

tt::std::vector<PictureResult> MediaLoader::take() {
    tt::std::vector<PictureResult> ready;
    std::lock_guard<std::mutex> lock(mutex);
    if (thread == nullptr || done.load()) {
        ready.swap(results);
        return ready;
    }
    // Avatars wait for the end of their batch
    tt::std::vector<PictureResult> waiting;
    for (auto& result : results) {
        (result.request.avatar ? waiting : ready).push_back(std::move(result));
    }
    results.swap(waiting);
    return ready;
}

void MediaLoader::join() {
    if (thread != nullptr) {
        thread_join(thread, portMAX_DELAY, pdMS_TO_TICKS(20));
        thread_free(thread);
        thread = nullptr;
    }
    http_client_free(client);
    client = nullptr;
    batch.clear();
}

void MediaLoader::finish() {
    join();
    done = false;
}

void MediaLoader::cancel() {
    cancelled = true;
    if (client != nullptr) http_client_cancel(client);
    join();
    done = false;
    std::lock_guard<std::mutex> lock(mutex);
    for (auto& result : results) web::freeImageMemory(result.pixels);
    results.clear();
}

}
