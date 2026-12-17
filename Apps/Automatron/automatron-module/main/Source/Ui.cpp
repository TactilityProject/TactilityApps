// SPDX-License-Identifier: GPL-3.0-or-later
#include "Ui.h"

#include <lvgl/listener.h>
#include <lvgl/lvgl.h>

#include <atomic>

namespace {

std::atomic<bool> running = false;

void onStarted(void*) {
    running = true;
}

void onStopping(void*) {
    // Waits for the widget access that is going on
    lvgl_lock();
    running = false;
    lvgl_unlock();
}

LvglListener listener = {
    .on_started = onStarted,
    .on_stopping = onStopping,
    .context = nullptr,
};

}

error_t uiStart() {
    return lvgl_listener_add(&listener);
}

void uiStop() {
    lvgl_listener_remove(&listener);
}

bool uiIsRunning() {
    return running;
}

bool uiLock() {
    if (!running) {
        return false;
    }
    lvgl_lock();
    // It can stop while this waits for the lock
    if (!running) {
        lvgl_unlock();
        return false;
    }
    return true;
}

void uiUnlock() {
    lvgl_unlock();
}
