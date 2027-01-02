// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <tactility/drivers/wifi.h>

#include <http/server.h>

#include "App.h"

namespace auth {

/**
 * The web page that adds accounts from another device. It only takes accounts in, and it hands them
 * to the inbox. Only the app task uses this class, without the LVGL lock held.
 */
class WebAdd {
    static constexpr size_t TOKEN_LENGTH = 8;
    static constexpr size_t PASSWORD_LENGTH = 10;

    Inbox* inbox;
    HttpServer* server = nullptr;
    char pagePath[TOKEN_LENGTH + 2] = {};
    char pageSlashPath[TOKEN_LENGTH + 3] = {};
    char textPath[TOKEN_LENGTH + 8] = {};
    char imagePath[TOKEN_LENGTH + 9] = {};
    char joinCode[96] = {};
    char hotspotName[33] = {};
    char hotspotPassword[PASSWORD_LENGTH + 1] = {};
    bool hotspot = false;
    bool radioWasOff = false;

    void describe(WebState& state) const;

public:
    explicit WebAdd(Inbox* inbox) : inbox(inbox) {}
    ~WebAdd() { stop(); }
    WebAdd(const WebAdd&) = delete;
    WebAdd& operator=(const WebAdd&) = delete;

    bool isRunning() const { return server != nullptr; }
    /** Starts the server, or keeps it running, and describes how to reach it. */
    void start(WebState& state);
    /** Starts the access point of the device and describes how to reach the server through it. */
    void startHotspot(WebState& state);
    /** Stops the server and the access point. */
    void stop();
};

}
