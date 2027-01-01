// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <tactility/error.h>

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** What the module exposes over USB. */
typedef enum {
    SCREENSTREAMER_MODE_PC_APP = 0,
    SCREENSTREAMER_MODE_DISPLAYLINK = 1,
    SCREENSTREAMER_MODE_GUD = 2,
} ScreenStreamerMode;

/** PC App mode options. Monitor modes ignore these. */
typedef enum {
    SCREENSTREAMER_OPTION_USB_AUDIO = 1u << 0,
    SCREENSTREAMER_OPTION_TOUCH_INPUT = 1u << 1,
    SCREENSTREAMER_OPTION_KEYBOARD_INPUT = 1u << 2,
    SCREENSTREAMER_OPTION_ALL = SCREENSTREAMER_OPTION_USB_AUDIO |
                              SCREENSTREAMER_OPTION_TOUCH_INPUT |
                              SCREENSTREAMER_OPTION_KEYBOARD_INPUT,
} ScreenStreamerOption;

/** Runtime state of the USB transport and the active streaming session. */
struct ScreenStreamerStatus {
    bool running;
    bool configured;
    bool active;
    uint32_t sessions;
    uint32_t swaps;
    uint64_t bytes;
    uint16_t width;
    uint16_t height;
    uint32_t session;
    bool exit_requested;
    bool restart_requested;
};

/** Start the high-speed USB device on Tab5's USB-A port in the given mode. Stops usbhost0 while active. */
error_t screenstreamer_start(ScreenStreamerMode mode);

/** Same as screenstreamer_start(), with PC App options (a bitmask of ScreenStreamerOption values). */
error_t screenstreamer_start_with_options(ScreenStreamerMode mode, uint32_t options);

/** Stop the USB device and give the port back to usbhost0. */
error_t screenstreamer_stop(void);

/** Fills in the current status. Safe to call from any task. */
error_t screenstreamer_get_status(struct ScreenStreamerStatus* out);

#ifdef __cplusplus
}
#endif
