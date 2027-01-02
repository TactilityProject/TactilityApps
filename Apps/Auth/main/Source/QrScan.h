// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <tactility/drivers/camera.h>

#include "App.h"
#include "QrDecoder.h"

namespace auth {

/** The camera preview that looks for 2FA QR codes. Only the app task uses it. */
class QrScan {
    CameraHandle camera = nullptr;
    // Two buffers, so the one on screen isn't written to
    uint8_t* pictures[2] = {};
    size_t capacity = 0;
    int shown = 0;
    QrDecoder decoder;

    void freePictures(App& app);

public:
    static bool hasCamera();

    bool isRunning() const { return camera != nullptr; }
    bool start();
    /** Shows the next frame and delivers the 2FA links in it. */
    void poll(App& app);
    void stop(App& app);
};

}
