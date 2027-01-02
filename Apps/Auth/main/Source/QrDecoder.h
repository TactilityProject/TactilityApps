// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <stddef.h>
#include <stdint.h>

struct quirc;

namespace auth {

/** Finds QR codes in grayscale pictures. */
class QrDecoder {
    quirc* decoder = nullptr;
    int width = 0;
    int height = 0;

public:
    QrDecoder() = default;
    ~QrDecoder();
    QrDecoder(const QrDecoder&) = delete;
    QrDecoder& operator=(const QrDecoder&) = delete;

    /** @return the width * height byte buffer to fill before scan(), or nullptr when out of memory */
    uint8_t* begin(int width, int height);

    using TextSink = void (*)(const char* text, void* context);

    /** Passes the text of every readable code to the sink. @return the number of codes passed */
    int scan(TextSink sink, void* context);
};

/**
 * Converts an RGB565 picture to grayscale, keeping every step-th pixel of every step-th row.
 * The output holds (width / step) * (height / step) bytes.
 */
void rgb565ToGray(const uint8_t* pixels, int width, int height, int step, uint8_t* out);

}
