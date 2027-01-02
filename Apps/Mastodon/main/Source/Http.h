// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <http/client.h>

#include <atomic>
#include <cstdint>
#include <string>

namespace mastodon {

struct HttpResult {
    int status = 0;
    std::string body;
    std::string error;
    /** A POST may have been carried out although it failed: it must not be repeated without asking */
    bool uncertain = false;
};

// One request at a time. cancel() is the only method callable from another task.
class Http {
public:
    Http();
    ~Http();
    Http(const Http&) = delete;
    Http& operator=(const Http&) = delete;

    /** @param contentType the type of the body, empty for a form */
    HttpResult request(const std::string& origin, const std::string& path, const char* method,
                       const std::string& token = {}, const std::string& body = {},
                       const std::string& idempotencyKey = {}, const std::string& contentType = {});
    /** Waits between requests. @return false when cancelled */
    bool wait(uint32_t milliseconds);
    void cancel();
    bool valid() const { return client != nullptr; }

private:
    HttpClient* client;
    std::atomic<bool> cancelled { false };
};

}
