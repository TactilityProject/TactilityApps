// SPDX-License-Identifier: GPL-3.0-or-later
#include "WebAdd.h"

#include <stdio.h>
#include <string.h>

#include <tactility/device.h>
#include <tactility/freertos/task.h>

#include <AppLocalisation.h>
#include <crypt/crypt.h>

#include "Import.h"
#include "Inbox.h"
#include "Memory.h"
#include "QrDecoder.h"
#include "WebPage.h"

namespace auth {

namespace {

constexpr uint16_t PORT = 8080;
constexpr uint32_t SERVER_STACK = 12288;
constexpr size_t TEXT_MAX = 8192 + NAME_SIZE;
// The smallest QR code has 21 modules
constexpr uint32_t IMAGE_SIDE_MIN = 21;
constexpr uint32_t IMAGE_SIDE_MAX = 640;
constexpr int ADDRESS_ATTEMPTS = 30;
// Without characters that look alike
constexpr char ALPHABET[] = "abcdefghjkmnpqrstuvwxyz23456789";

void randomText(char* out, size_t length) {
    uint8_t bytes[16];
    size_t at = 0;
    while (at < length) {
        crypt_generate_iv(bytes);
        for (size_t i = 0; i < sizeof(bytes) && at < length; i++) {
            // Bytes past the last whole multiple of the alphabet would favour its start
            constexpr unsigned size = sizeof(ALPHABET) - 1;
            if (bytes[i] < 256 / size * size) out[at++] = ALPHABET[bytes[i] % size];
        }
    }
    out[length] = '\0';
    crypto_wipe(bytes, sizeof(bytes));
}

bool receiveBody(HttpServerRequest* request, uint8_t* out, size_t length) {
    size_t done = 0;
    while (done < length) {
        const int count = http_server_request_receive(request, out + done, length - done);
        if (count <= 0) return false;
        done += static_cast<size_t>(count);
    }
    return true;
}

error_t reply(HttpServerRequest* request, int added, size_t dropped) {
    char message[96];
    if (dropped > 0) {
        snprintf(message, sizeof(message), "Sent %d. %u didn't fit. Auth holds at most 100 accounts.",
                 added > 0 ? added : 0, static_cast<unsigned>(dropped));
        // An error status makes the page keep the text
        return http_server_request_send_error(request, 409, message);
    }
    if (added < 0) return http_server_request_send_error(request, 400, "Not a secret key or a supported 2FA link.");
    if (added == 0) return http_server_request_send_error(request, 400, "Nothing was added. Only time-based (TOTP) accounts work.");
    snprintf(message, sizeof(message), "Sent %d account%s. Check the device.", added, added == 1 ? "" : "s");
    return http_server_request_send_string(request, message);
}

error_t onPage(HttpServerRequest* request, void*) {
    http_server_request_set_content_type(request, "text/html; charset=utf-8");
    http_server_request_set_header(request, "Cache-Control", "no-store");
    return http_server_request_send(request, WEB_PAGE, sizeof(WEB_PAGE) - 1);
}

error_t onText(HttpServerRequest* request, void* context) {
    auto* inbox = static_cast<Inbox*>(context);
    const uint64_t length = http_server_request_get_content_length(request);
    if (length == 0 || length > TEXT_MAX) return http_server_request_send_error(request, 413, "Too long or empty.");
    SecureBytes body(static_cast<size_t>(length) + 1);
    if (body.data() == nullptr) return http_server_request_send_error(request, 507, "The device is out of memory.");
    if (!receiveBody(request, body.data(), static_cast<size_t>(length))) {
        return http_server_request_send_error(request, 400, "Incomplete request.");
    }
    body.data()[length] = '\0';
    char* name = reinterpret_cast<char*>(body.data());
    char* value = strchr(name, '\n');
    if (value == nullptr) return http_server_request_send_error(request, 400, "Incomplete request.");
    *value++ = '\0';
    size_t dropped = 0;
    const int added = deliver(*inbox, name, value, &dropped);
    return reply(request, added, dropped);
}

struct ImageResult {
    Inbox* inbox;
    int added = -1;
    size_t dropped = 0;
};

void onImageText(const char* text, void* context) {
    auto* result = static_cast<ImageResult*>(context);
    // A picture of anything else than a 2FA link must not become a secret
    if (strncmp(text, "otpauth", 7) != 0) return;
    size_t dropped = 0;
    const int added = deliver(*result->inbox, "", text, &dropped);
    result->dropped += dropped;
    if (added >= 0) result->added = (result->added < 0 ? 0 : result->added) + added;
}

error_t onImage(HttpServerRequest* request, void* context) {
    char query[48] = {};
    http_server_request_get_query(request, query, sizeof(query));
    uint32_t width = 0;
    uint32_t height = 0;
    if (!findNumber(query, "w", IMAGE_SIDE_MIN, IMAGE_SIDE_MAX, width) ||
        !findNumber(query, "h", IMAGE_SIDE_MIN, IMAGE_SIDE_MAX, height) ||
        http_server_request_get_content_length(request) != static_cast<uint64_t>(width) * height) {
        return http_server_request_send_error(request, 400, "Unexpected picture size.");
    }
    QrDecoder decoder;
    uint8_t* image = decoder.begin(static_cast<int>(width), static_cast<int>(height));
    if (image == nullptr) return http_server_request_send_error(request, 507, "The device is out of memory for this picture.");
    if (!receiveBody(request, image, static_cast<size_t>(width) * height)) {
        return http_server_request_send_error(request, 400, "Incomplete request.");
    }
    ImageResult result { static_cast<Inbox*>(context) };
    if (decoder.scan(onImageText, &result) == 0) {
        return http_server_request_send_error(request, 422, "No QR code found. Crop the picture to the code and try again.");
    }
    return reply(request, result.added, result.dropped);
}

/** @return the Wi-Fi device to be released with device_put(), or nullptr when there's none */
Device* findWifi() {
    Device* wifi = nullptr;
    return device_get_first_by_type(&WIFI_TYPE, &wifi) == ERROR_NONE ? wifi : nullptr;
}

}

void WebAdd::describe(WebState& state) const {
    state.url[0] = '\0';
    state.joinCode[0] = '\0';
    state.canStartHotspot = false;
    const unsigned port = http_server_get_port(server);
    char address[16] = {};
    Device* wifi = findWifi();
    if (hotspot) {
        snprintf(state.network, sizeof(state.network), tr("Hotspot %s, password %s"), hotspotName, hotspotPassword);
        snprintf(state.joinCode, sizeof(state.joinCode), "%s", joinCode);
        if (wifi != nullptr && wifi_access_point_get_ipv4_address(wifi, address) == ERROR_NONE) {
            snprintf(state.url, sizeof(state.url), "http://%s:%u%s", address, port, pagePath);
        }
    } else if (wifi == nullptr) {
        // Without a Wi-Fi driver the operating system manages the network, as in the simulator
        snprintf(state.network, sizeof(state.network), "%s", tr("Open on this computer:"));
        snprintf(state.url, sizeof(state.url), "http://localhost:%u%s", port, pagePath);
    } else {
        state.canStartHotspot = true;
        WifiStationState station = WIFI_STATION_STATE_DISCONNECTED;
        if (wifi_get_station_state(wifi, &station) == ERROR_NONE && station == WIFI_STATION_STATE_CONNECTED &&
            wifi_station_get_ipv4_address(wifi, address) == ERROR_NONE) {
            snprintf(state.network, sizeof(state.network), "%s", tr("On the same Wi-Fi, open:"));
            snprintf(state.url, sizeof(state.url), "http://%s:%u%s", address, port, pagePath);
        } else {
            snprintf(state.network, sizeof(state.network), "%s", tr("Not connected to Wi-Fi. Connect, or start the hotspot."));
        }
    }
    if (wifi != nullptr) device_put(wifi);
}

void WebAdd::start(WebState& state) {
    if (server == nullptr) {
        char token[TOKEN_LENGTH + 1];
        randomText(token, TOKEN_LENGTH);
        snprintf(pagePath, sizeof(pagePath), "/%s", token);
        snprintf(pageSlashPath, sizeof(pageSlashPath), "/%s/", token);
        snprintf(textPath, sizeof(textPath), "/%s/text", token);
        snprintf(imagePath, sizeof(imagePath), "/%s/image", token);
        const HttpServerRequestHandler handlers[] = {
            { pagePath, HTTP_METHOD_GET, onPage, nullptr },
            { pageSlashPath, HTTP_METHOD_GET, onPage, nullptr },
            { textPath, HTTP_METHOD_POST, onText, inbox },
            { imagePath, HTTP_METHOD_POST, onImage, inbox },
        };
        const HttpServerConfig config = {
            .port = PORT,
            .address = "0.0.0.0",
            .stack_size = SERVER_STACK,
            .handlers = handlers,
            .handler_count = sizeof(handlers) / sizeof(handlers[0]),
        };
        server = http_server_alloc(&config);
        if (server == nullptr || http_server_start(server) != ERROR_NONE) {
            http_server_free(server);
            server = nullptr;
            state = WebState();
            snprintf(state.network, sizeof(state.network), "%s", tr("Could not start the web server."));
            return;
        }
    }
    describe(state);
}

void WebAdd::startHotspot(WebState& state) {
    if (server == nullptr) return;
    Device* wifi = hotspot ? nullptr : findWifi();
    // A repeated request, or no Wi-Fi: the page keeps showing how to reach the server
    if (wifi == nullptr) {
        describe(state);
        return;
    }

    WifiRadioState radio = WIFI_RADIO_STATE_ON;
    radioWasOff = wifi_get_radio_state(wifi, &radio) == ERROR_NONE && radio == WIFI_RADIO_STATE_OFF;
    if (radioWasOff) wifi_set_radio_on(wifi);

    WifiAccessPointConfig config = {};
    char suffix[5];
    randomText(suffix, 4);
    snprintf(config.ssid, sizeof(config.ssid), "Auth-%s", suffix);
    randomText(hotspotPassword, PASSWORD_LENGTH);
    memcpy(config.password, hotspotPassword, sizeof(hotspotPassword));
    error_t error = ERROR_RESOURCE;
    for (int attempt = 0; attempt < ADDRESS_ATTEMPTS && error != ERROR_NONE; attempt++) {
        // The radio may still be starting
        error = wifi_access_point_start(wifi, &config);
        if (error != ERROR_NONE) vTaskDelay(pdMS_TO_TICKS(100));
    }
    if (error == ERROR_NONE) {
        hotspot = true;
        snprintf(hotspotName, sizeof(hotspotName), "%s", config.ssid);
        snprintf(joinCode, sizeof(joinCode), "WIFI:T:WPA;S:%.32s;P:%s;;", hotspotName, hotspotPassword);
        char address[16] = {};
        for (int attempt = 0; attempt < ADDRESS_ATTEMPTS; attempt++) {
            if (wifi_access_point_get_ipv4_address(wifi, address) == ERROR_NONE) break;
            vTaskDelay(pdMS_TO_TICKS(100));
        }
    } else if (radioWasOff) {
        wifi_set_radio_off(wifi);
    }
    crypto_wipe(config.password, sizeof(config.password));
    device_put(wifi);
    describe(state);
    if (!hotspot) snprintf(state.network, sizeof(state.network), "%s", tr("Could not start the hotspot."));
}

void WebAdd::stop() {
    if (server != nullptr) {
        http_server_free(server);
        server = nullptr;
    }
    if (hotspot) {
        Device* wifi = findWifi();
        if (wifi != nullptr) {
            wifi_access_point_stop(wifi);
            if (radioWasOff) wifi_set_radio_off(wifi);
            device_put(wifi);
        }
        hotspot = false;
    }
    crypto_wipe(joinCode, sizeof(joinCode));
    crypto_wipe(hotspotPassword, sizeof(hotspotPassword));
}

}
