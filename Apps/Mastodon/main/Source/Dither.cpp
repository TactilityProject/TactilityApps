// SPDX-License-Identifier: GPL-3.0-or-later
#include "Dither.h"

#include <cstdlib>
#include <cstring>

namespace mastodon {
namespace {

int luminance(const uint8_t* pixels, size_t index, bool alpha) {
    int red, green, blue;
    if (alpha) {
        const uint8_t* pixel = pixels + index * 4;
        const int opacity = pixel[3];
        const int paper = 255 - opacity;
        blue = (pixel[0] * opacity) / 255 + paper;
        green = (pixel[1] * opacity) / 255 + paper;
        red = (pixel[2] * opacity) / 255 + paper;
    } else {
        uint16_t colour;
        memcpy(&colour, pixels + index * 2, 2);
        red = ((colour >> 11) & 0x1F) * 255 / 31;
        green = ((colour >> 5) & 0x3F) * 255 / 63;
        blue = (colour & 0x1F) * 255 / 31;
    }
    return (red * 299 + green * 587 + blue * 114) / 1000;
}

}

bool ditherToBlackAndWhite(const uint8_t* pixels, uint32_t width, uint32_t height, bool alpha, uint8_t* out) {
    // One cell of margin on each side, so that the edges need no special case
    auto* rows = static_cast<int*>(calloc(2 * (width + 2), sizeof(int)));
    if (rows == nullptr) return false;
    int* current = rows + 1;
    int* below = rows + width + 3;
    for (uint32_t y = 0; y < height; y++) {
        for (uint32_t x = 0; x < width; x++) {
            const size_t index = static_cast<size_t>(y) * width + x;
            const int value = luminance(pixels, index, alpha) + current[x] / 16;
            const int result = value < 128 ? 0 : 255;
            out[index] = static_cast<uint8_t>(result);
            const int error = value - result;
            const int column = static_cast<int>(x);
            current[column + 1] += error * 7;
            below[column - 1] += error * 3;
            below[column] += error * 5;
            below[column + 1] += error;
        }
        int* done = current;
        current = below;
        below = done;
        memset(below - 1, 0, (width + 2) * sizeof(int));
    }
    free(rows);
    return true;
}

}
