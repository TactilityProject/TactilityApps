#include "Fetcher.h"

#include <AppLocalisation.h>

#include <tactility/log.h>

#include <cstring>

namespace {

constexpr auto* TAG = "RssFetcher";
#ifdef ESP_PLATFORM
constexpr size_t STACK_SIZE = 16 * 1024;
#else
constexpr size_t STACK_SIZE = 64 * 1024;
#endif
constexpr int MAX_REDIRECTS = 5;
constexpr size_t MAX_BYTES = 2 * 1024 * 1024;

/** Puts @a value where the translated text has "%s" */
void fill(std::string& text, const std::string& value) {
    const auto at = text.find("%s");
    if (at != std::string::npos) text.replace(at, 2, value);
}

const char* describe(HttpClientFailure failure) {
    switch (failure) {
        case HTTP_CLIENT_FAILURE_URL: return tr("Invalid address");
        case HTTP_CLIENT_FAILURE_CONNECT: return tr("Can't connect");
        case HTTP_CLIENT_FAILURE_CERTIFICATE: return tr("Certificate not trusted");
        case HTTP_CLIENT_FAILURE_MEMORY: return tr("Out of memory");
        default: return tr("Connection failed");
    }
}

}

void Fetcher::init(TaskEventGroup* group, uint32_t bit) {
    eventGroup = group;
    eventBit = bit;
}

void Fetcher::start(std::vector<FetchRequest> newRequests) {
    cancel();
    requests = std::move(newRequests);
    results.clear();
    done = false;
    cancelled = false;
    completed = 0;
    client = http_client_alloc();
    if (client != nullptr) {
        http_client_set_header(client, "User-Agent", "Tactility (RSS reader)");
        http_client_set_header(client, "Accept", "application/rss+xml,application/atom+xml,application/xml;q=0.9,*/*;q=0.1");
        http_client_set_header(client, "Accept-Encoding", "identity");
        thread = thread_alloc_full("rss_fetch", STACK_SIZE, threadMain, this, tskNO_AFFINITY);
        if (thread != nullptr && thread_start(thread) == ERROR_NONE) return;
        if (thread != nullptr) thread_free(thread);
        thread = nullptr;
        http_client_free(client);
        client = nullptr;
    }
    // Reported like any other failure, so the caller has one path
    for (const auto& request : requests) {
        results.push_back({ request.sourceId, tr("Out of memory"), "", {} });
    }
    done = true;
    task_event_group_signal(eventGroup, eventBit);
}

void Fetcher::join() {
    if (thread != nullptr) {
        thread_join(thread, portMAX_DELAY, pdMS_TO_TICKS(20));
        thread_free(thread);
        thread = nullptr;
    }
    if (client != nullptr) {
        http_client_free(client);
        client = nullptr;
    }
}

void Fetcher::cancel() {
    cancelled = true;
    if (client != nullptr) http_client_cancel(client);
    join();
    results.clear();
    done = false;
}

std::vector<FetchResult> Fetcher::finish() {
    join();
    done = false;
    return std::move(results);
}

int32_t Fetcher::threadMain(void* context) {
    auto* fetcher = static_cast<Fetcher*>(context);
    for (const auto& request : fetcher->requests) {
        if (fetcher->cancelled) break;
        FetchResult result;
        result.sourceId = request.sourceId;
        fetcher->fetch(request, result);
        fetcher->results.push_back(std::move(result));
        fetcher->completed++;
        task_event_group_signal(fetcher->eventGroup, fetcher->eventBit);
    }
    fetcher->done = true;
    task_event_group_signal(fetcher->eventGroup, fetcher->eventBit);
    return 0;
}

void Fetcher::fetch(const FetchRequest& request, FetchResult& result) {
    std::string url = request.url;
    for (int redirect = 0; redirect <= MAX_REDIRECTS; redirect++) {
        if (http_client_open(client, url.c_str()) != ERROR_NONE) {
            result.error = describe(http_client_get_failure(client));
            return;
        }
        const int status = http_client_get_status_code(client);
        if (status == 301 || status == 302 || status == 303 || status == 307 || status == 308) {
            const char* location = http_client_get_header(client, "location");
            url = rss::resolveUrl(url, location != nullptr ? location : "");
            if (url.empty()) {
                result.error = tr("Bad redirect");
                break;
            }
            continue;
        }
        if (status != 200) {
            result.error = tr("Server error %s");
            fill(result.error, std::to_string(status));
            break;
        }
        const char* encoding = http_client_get_header(client, "content-encoding");
        if (encoding != nullptr && encoding[0] != 0 && strcmp(encoding, "identity") != 0) {
            result.error = tr("Compressed feeds are not supported");
            break;
        }

        rss::Parser parser;
        char buffer[1024];
        size_t total = 0;
        int count = 0;
        while (!cancelled && !parser.isFull() && total < MAX_BYTES &&
            (count = http_client_read(client, buffer, sizeof(buffer))) > 0) {
            parser.feed(buffer, count);
            total += count;
        }
        // At the limit, one more byte tells a feed of exactly that size from a longer one
        bool tooLarge = false;
        if (!cancelled && !parser.isFull() && total >= MAX_BYTES && count > 0) {
            count = http_client_read(client, buffer, 1);
            tooLarge = count > 0;
        }
        if (count < 0) {
            result.error = describe(http_client_get_failure(client));
        } else if (tooLarge) {
            // Part of the list would replace the saved one, and lose what was read
            result.error = tr("Feed is too large");
        } else if (!parser.isFeed()) {
            const char* type = http_client_get_header(client, "content-type");
            // Not the address or the content: either can hold a private token
            LOG_W(TAG, "Not a feed: source %u, type %s, %u bytes", static_cast<unsigned>(request.sourceId),
                type != nullptr ? type : "?", static_cast<unsigned>(total));
            result.error = tr("No RSS or Atom data (%s bytes)");
            fill(result.error, std::to_string(total));
        } else {
            result.title = std::move(parser.title);
            result.items = std::move(parser.items);
        }
        http_client_close(client);
        return;
    }
    if (result.error.empty()) result.error = tr("Too many redirects");
    http_client_close(client);
}
