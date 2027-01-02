// SPDX-License-Identifier: GPL-3.0-or-later
#include "QrDecoder.h"

#include <string.h>

extern "C" {
#include <quirc.h>
}

#include <quirc_alloc.h>
#include "Memory.h"

namespace auth {

QrDecoder::~QrDecoder() {
    if (decoder != nullptr) quirc_destroy(decoder);
}

uint8_t* QrDecoder::begin(int newWidth, int newHeight) {
    if (decoder == nullptr) decoder = quirc_new();
    if (decoder == nullptr) return nullptr;
    if (newWidth != width || newHeight != height) {
        width = 0;
        height = 0;
        if (quirc_resize(decoder, newWidth, newHeight) != 0) return nullptr;
        width = newWidth;
        height = newHeight;
    }
    return quirc_begin(decoder, nullptr, nullptr);
}

int QrDecoder::scan(TextSink sink, void* context) {
    if (decoder == nullptr || width == 0) return 0;
    quirc_end(decoder);
    const int codes = quirc_count(decoder);
    if (codes == 0) return 0;

    // Too large for the stack
    SecureBytes codeMemory(sizeof(quirc_code));
    SecureBytes dataMemory(sizeof(quirc_data));
    if (codeMemory.data() == nullptr || dataMemory.data() == nullptr) return 0;
    auto* code = reinterpret_cast<quirc_code*>(codeMemory.data());
    auto* data = reinterpret_cast<quirc_data*>(dataMemory.data());

    int passed = 0;
    for (int i = 0; i < codes; i++) {
        quirc_extract(decoder, i, code);
        quirc_decode_error_t error = quirc_decode(code, data);
        if (error == QUIRC_ERROR_DATA_ECC) {
            quirc_flip(code);
            error = quirc_decode(code, data);
        }
        if (error != QUIRC_SUCCESS) continue;
        const int length = data->payload_len < static_cast<int>(sizeof(data->payload)) - 1
            ? data->payload_len : static_cast<int>(sizeof(data->payload)) - 1;
        // The sink takes a C string, which would drop everything after a zero byte
        if (memchr(data->payload, 0, static_cast<size_t>(length)) != nullptr) continue;
        data->payload[length] = '\0';
        sink(reinterpret_cast<const char*>(data->payload), context);
        passed++;
    }
    return passed;
}

void rgb565ToGray(const uint8_t* pixels, int width, int height, int step, uint8_t* out) {
    for (int y = 0; y < height / step; y++) {
        const uint8_t* row = pixels + static_cast<size_t>(y) * step * width * 2;
        for (int x = 0; x < width / step; x++) {
            const uint8_t* pixel = row + static_cast<size_t>(x) * step * 2;
            const unsigned value = pixel[0] | pixel[1] << 8;
            const unsigned red = (value >> 11) << 3;
            const unsigned green = ((value >> 5) & 0x3f) << 2;
            const unsigned blue = (value & 0x1f) << 3;
            *out++ = static_cast<uint8_t>((red * 77 + green * 150 + blue * 29) >> 8);
        }
    }
}

}

extern "C" {

void* quirc_malloc(size_t size) { return auth::allocate(size); }

void* quirc_calloc(size_t count, size_t size) {
    if (size != 0 && count > SIZE_MAX / size) return nullptr;
    void* memory = auth::allocate(count * size);
    if (memory != nullptr) memset(memory, 0, count * size);
    return memory;
}

void quirc_free(void* pointer) {
    if (pointer != nullptr) auth::release(pointer);
}

}
