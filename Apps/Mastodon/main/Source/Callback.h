// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <http/server.h>
#include <tactility/concurrent/task_event_group.h>

#include <mutex>
#include <string>

namespace mastodon {

struct CallbackResult {
    /** The authorization code, or empty when the server sent an error */
    std::string code;
    std::string error;
};

/**
 * Receives the browser's redirect after authorization on another device, on the local network:
 * http://<this device>:<port>/callback?code=...&state=...
 * Only a request with the state of the current sign-in counts, and only the first one.
 * All functions belong on the app task. stop() can wait for a request that is being answered, so it must not be
 * called with the LVGL lock held.
 */
class CallbackServer {
public:
    ~CallbackServer();

    /**
     * Starts listening on a free port of the Wi-Fi network's address, and signals @a bit when a redirect arrived.
     * @param[out] redirectUri the address to register as the redirect URI
     * @return false when there is no Wi-Fi address, or the server can't be started
     */
    bool start(TaskEventGroup* group, uint32_t bit, const std::string& expectedState, std::string& redirectUri);
    void stop();
    bool isRunning() const { return server != nullptr; }
    /** @return true once, with the redirect that arrived */
    bool take(CallbackResult& out);

private:
    HttpServer* server = nullptr;
    TaskEventGroup* eventGroup = nullptr;
    uint32_t eventBit = 0;
    // Shared with the server's task
    std::mutex mutex;
    std::string state;
    bool received = false;
    bool taken = false;
    CallbackResult result;

    static error_t handle(HttpServerRequest* request, void* context);
};

}
