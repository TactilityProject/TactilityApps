// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <screenstreamer.h>

namespace screenstreamer {

error_t start(ScreenStreamerMode mode, uint32_t options = SCREENSTREAMER_OPTION_ALL);
error_t stop();
void get_status(ScreenStreamerStatus* out);

} // namespace screenstreamer
