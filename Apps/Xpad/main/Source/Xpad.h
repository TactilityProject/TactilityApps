// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <tactility/driver.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Binds to the HID device of a controller and creates its gamepad device */
extern struct Driver xpad_driver;

/** The driver of the gamepad devices that xpad_driver creates */
extern struct Driver xpad_gamepad_driver;

#ifdef __cplusplus
}
#endif
