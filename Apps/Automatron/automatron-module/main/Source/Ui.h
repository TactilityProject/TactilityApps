// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <tactility/error.h>

/** Starts following whether LVGL is running */
error_t uiStart();

void uiStop();

bool uiIsRunning();

/**
 * Locks LVGL. Widgets can only be accessed when this succeeds.
 * @return false when LVGL isn't running, e.g. while a fullscreen app uses the display. It isn't locked then.
 */
bool uiLock();

void uiUnlock();
