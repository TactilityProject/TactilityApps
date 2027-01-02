// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>

namespace mastodon {

/**
 * Converts a picture to 8-bit pixels that are black or white, with Floyd-Steinberg dithering.
 * @param pixels RGB565, or BGRA with alpha. Transparent pixels are composited onto white.
 * @param[out] out width * height bytes of 0 or 255
 * @return false when there is no memory for the error rows
 */
bool ditherToBlackAndWhite(const uint8_t* pixels, uint32_t width, uint32_t height, bool alpha, uint8_t* out);

}
