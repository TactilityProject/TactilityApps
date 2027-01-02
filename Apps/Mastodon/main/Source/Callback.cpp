// SPDX-License-Identifier: GPL-3.0-or-later
#include "Callback.h"
#include "Text.h"

#include <AppLocalisation.h>
#include <tactility/device.h>
#include <tactility/drivers/wifi.h>

#include <cstring>

namespace mastodon {
namespace {

constexpr size_t MAX_QUERY = 2048;
#ifdef ESP_PLATFORM
constexpr uint32_t STACK_SIZE = 8 * 1024;
#else
constexpr uint32_t STACK_SIZE = 64 * 1024;
#endif

constexpr const char* PAGE_START =
    "<!DOCTYPE html><html><head><meta charset=\"utf-8\">"
    "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\"><title>Tactility Mastodon</title>"
    "</head><body style=\"font-family:sans-serif;margin:2em\"><h1>";
constexpr const char* PAGE_END = "</p></body></html>";

std::string page(const char* title, const char* text) {
    return std::string(PAGE_START) + title + "</h1><p>" + text + PAGE_END;
}

error_t respond(HttpServerRequest* request, status_code_t status, const char* title, const char* text) {
    http_server_request_set_status(request, status);
    http_server_request_set_content_type(request, "text/html; charset=utf-8");
    // The page is shown once, and the address held the code
    http_server_request_set_header(request, "Cache-Control", "no-store");
    http_server_request_set_header(request, "Referrer-Policy", "no-referrer");
    return http_server_request_send_string(request, page(title, text).c_str());
}

/** The device's address on the Wi-Fi network, e.g. "192.168.1.23" */
bool wifiAddress(std::string& out) {
    Device* device = nullptr;
    if (device_get_first_by_type(&WIFI_TYPE, &device) != ERROR_NONE) return false;
    char address[16] = {};
    const bool ok = device_is_ready(device) && wifi_station_get_ipv4_address(device, address) == ERROR_NONE;
    device_put(device);
    address[sizeof(address) - 1] = '\0';
    if (!ok || address[0] == '\0' || std::strcmp(address, "0.0.0.0") == 0) return false;
    out = address;
    return true;
}

}

CallbackServer::~CallbackServer() {
    stop();
}

bool CallbackServer::start(TaskEventGroup* group, uint32_t bit, const std::string& expectedState,
                           std::string& redirectUri) {
    stop();
    std::string address;
    if (expectedState.empty() || !wifiAddress(address)) return false;
    {
        std::lock_guard lock(mutex);
        state = expectedState;
        received = false;
        taken = false;
        result = {};
    }
    eventGroup = group;
    eventBit = bit;

    const HttpServerRequestHandler handlers[] = {
        { "/callback", HTTP_METHOD_GET, handle, this },
    };
    HttpServerConfig config {};
    // A free port, so that nothing else that listens is in the way
    config.port = 0;
    config.address = "0.0.0.0";
    config.stack_size = STACK_SIZE;
    config.handlers = handlers;
    config.handler_count = 1;
    server = http_server_alloc(&config);
    if (server == nullptr) return false;
    if (http_server_start(server) != ERROR_NONE || http_server_get_port(server) == 0) {
        http_server_free(server);
        server = nullptr;
        return false;
    }
    redirectUri = "http://" + address + ":" + std::to_string(http_server_get_port(server)) + "/callback";
    return true;
}

void CallbackServer::stop() {
    if (server == nullptr) return;
    // Waits for a request that is being answered
    http_server_stop(server);
    http_server_free(server);
    server = nullptr;
    std::lock_guard lock(mutex);
    state.clear();
}

bool CallbackServer::take(CallbackResult& out) {
    std::lock_guard lock(mutex);
    if (!received || taken) return false;
    taken = true;
    out = std::move(result);
    result = {};
    return true;
}

error_t CallbackServer::handle(HttpServerRequest* request, void* context) {
    auto* self = static_cast<CallbackServer*>(context);
    char query[MAX_QUERY];
    if (http_server_request_get_query(request, query, sizeof(query)) >= sizeof(query)) {
        return respond(request, 414, tr("Sign-in failed"), tr("The address is too long."));
    }
    std::string value;
    RedirectOutcome outcome;
    bool duplicate = false;
    {
        std::lock_guard lock(self->mutex);
        outcome = parseRedirect(query, self->state, value);
        if (outcome == RedirectOutcome::Code || outcome == RedirectOutcome::Error) {
            duplicate = self->received;
            if (!duplicate) {
                self->received = true;
                if (outcome == RedirectOutcome::Code) self->result.code = std::move(value);
                else self->result.error = std::move(value);
            }
        }
    }
    if (duplicate) {
        return respond(request, 200, tr("Already done"), tr("This sign-in was already received. Return to your Tactility device."));
    }
    if (outcome == RedirectOutcome::WrongState || outcome == RedirectOutcome::Incomplete) {
        // An old page, or a request from elsewhere on the network
        return respond(request, 400, tr("Sign-in failed"),
                       tr("This link isn't for the sign-in that your Tactility device is waiting for. Start again "
                          "on the device."));
    }
    task_event_group_signal(self->eventGroup, self->eventBit);
    if (outcome == RedirectOutcome::Code) {
        return respond(request, 200, tr("Almost done"),
                       tr("Your Tactility device received the authorization and is signing in. You can close this page."));
    }
    return respond(request, 200, tr("Sign-in cancelled"), tr("Your Tactility device was told that access wasn't allowed."));
}

}
