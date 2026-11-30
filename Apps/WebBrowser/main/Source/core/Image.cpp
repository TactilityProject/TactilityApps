#include "Image.h"

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>

#ifdef ESP_PLATFORM
#include <tactility/memory.h>
#endif

namespace web {

#ifdef ESP_PLATFORM

namespace {
// Internal memory is needed for networking and the system: images must not take it
const MemoryPolicy EXTERNAL_ONLY = { MEMORY_CAPABILITY_EXTERNAL, 0, 0 };
}

void* allocImageMemory(size_t size) {
    return memory_alloc_with_policy(size, &EXTERNAL_ONLY);
}

static void* reallocImageMemory(void* pointer, size_t size) {
    return memory_realloc_with_policy(pointer, size, &EXTERNAL_ONLY);
}

void freeImageMemory(void* pointer) {
    memory_free(pointer);
}

#else

void* allocImageMemory(size_t size) {
    return malloc(size);
}

static void* reallocImageMemory(void* pointer, size_t size) {
    return realloc(pointer, size);
}

void freeImageMemory(void* pointer) {
    free(pointer);
}

#endif

namespace {

// Holds the size of the allocation, and keeps what follows aligned for any type
constexpr size_t HEADER = alignof(max_align_t) > sizeof(size_t) ? alignof(max_align_t) : sizeof(size_t);

// The decoder's memory, which stays within what was estimated. Only one image is decoded at a time.
size_t decoderUsed = 0;
size_t decoderLimit = 0;

void* decoderRealloc(void* pointer, size_t size) {
    auto* block = pointer != nullptr ? static_cast<char*>(pointer) - HEADER : nullptr;
    size_t previous = 0;
    if (block != nullptr) memcpy(&previous, block, sizeof(previous));
    if (size > decoderLimit || decoderUsed - previous > decoderLimit - size) return nullptr;
    auto* result = static_cast<char*>(block != nullptr ? reallocImageMemory(block, size + HEADER) : allocImageMemory(size + HEADER));
    if (result == nullptr) return nullptr;
    memcpy(result, &size, sizeof(size));
    decoderUsed = decoderUsed - previous + size;
    return result + HEADER;
}

void decoderFree(void* pointer) {
    if (pointer == nullptr) return;
    char* block = static_cast<char*>(pointer) - HEADER;
    size_t size = 0;
    memcpy(&size, block, sizeof(size));
    decoderUsed -= size;
    freeImageMemory(block);
}

}

}

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#pragma GCC diagnostic ignored "-Wimplicit-fallthrough"
#pragma GCC diagnostic ignored "-Wunused-but-set-variable"
#pragma GCC diagnostic ignored "-Wmisleading-indentation"
#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#define STBI_NO_SIMD
// Apps have no thread local storage
#define STBI_NO_THREAD_LOCALS
#define STBI_NO_FAILURE_STRINGS
#define STBI_MAX_DIMENSIONS 8192
#define STBI_MALLOC(size) web::decoderRealloc(nullptr, size)
#define STBI_REALLOC(pointer, size) web::decoderRealloc(pointer, size)
#define STBI_FREE(pointer) web::decoderFree(pointer)
#include "stb_image.h"
#pragma GCC diagnostic pop

namespace web {

namespace {

constexpr uint32_t MAX_DIMENSION = 8192;

uint32_t big16(const uint8_t* p) { return (p[0] << 8) | p[1]; }
uint32_t big32(const uint8_t* p) { return (big16(p) << 16) | big16(p + 2); }

ImageInfo readPng(const uint8_t* data, size_t size) {
    ImageInfo info;
    // Signature, then the IHDR chunk
    if (size < 33 || memcmp(data + 12, "IHDR", 4) != 0) return info;
    info.type = ImageType::Png;
    info.width = big32(data + 16);
    info.height = big32(data + 20);
    info.deep = data[24] == 16;
    const uint8_t colour = data[25];
    info.alpha = colour == 4 || colour == 6;
    info.progressive = data[28] != 0;
    // A tRNS chunk before the pixels also means transparency
    bool pixelsSeen = false;
    for (size_t at = 8; at + 12 <= size;) {
        const uint32_t length = big32(data + at);
        if (memcmp(data + at + 4, "IDAT", 4) == 0) {
            pixelsSeen = true;
            const size_t present = size - at - 8;
            info.compressed += static_cast<uint32_t>(length < present ? length : present);
        }
        if (!pixelsSeen && memcmp(data + at + 4, "tRNS", 4) == 0) info.alpha = true;
        if (length > size - at - 12) break;
        at += 12 + length;
    }
    return info;
}

ImageInfo readJpeg(const uint8_t* data, size_t size) {
    ImageInfo info;
    for (size_t at = 2; at + 4 <= size;) {
        if (data[at] != 0xFF) break;
        const uint8_t marker = data[at + 1];
        if (marker == 0xFF) {
            at++;
            continue;
        }
        const uint32_t length = big16(data + at + 2);
        // Baseline, extended and progressive frames. Others can't be decoded.
        if (marker >= 0xC0 && marker <= 0xC2) {
            if (at + 9 > size) break;
            info.type = ImageType::Jpeg;
            info.progressive = marker == 0xC2;
            info.height = big16(data + at + 5);
            info.width = big16(data + at + 7);
            info.fourComponents = at + 10 <= size && data[at + 9] == 4;
            break;
        }
        if (length < 2) break;
        at += 2 + length;
    }
    return info;
}

}

ImageInfo readImageInfo(const uint8_t* data, size_t size) {
    static constexpr uint8_t PNG[8] = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n' };
    if (size >= 8 && memcmp(data, PNG, 8) == 0) return readPng(data, size);
    if (size >= 4 && data[0] == 0xFF && data[1] == 0xD8) return readJpeg(data, size);
    return {};
}

uint64_t decodeMemory(const ImageInfo& info) {
    if (info.type == ImageType::Unknown || info.width == 0 || info.height == 0 ||
        info.width > MAX_DIMENSION || info.height > MAX_DIMENSION) {
        return 0;
    }
    // Rounded up to whole blocks
    const uint64_t pixels = static_cast<uint64_t>(info.width + 32) * (info.height + 32);
    // Decoder state and tables
    constexpr uint64_t OVERHEAD = 128 * 1024;
    if (info.type == ImageType::Jpeg) {
        // A full plane per component and the RGB result. Progressive also keeps all coefficients, 2 bytes each.
        const uint64_t components = info.fourComponents ? 4 : 3;
        return pixels * (components * (info.progressive ? 3 : 1) + 3) + OVERHEAD;
    }
    // Inflated rows, the unfiltered image, and its conversion to 4 channels
    uint64_t bytes = pixels * (info.deep ? 24 : 12);
    if (info.progressive) bytes += pixels * 4;
    // The pixel data is collected in a buffer that doubles when it is full
    return bytes + static_cast<uint64_t>(info.compressed) * 2 + OVERHEAD;
}

void fitImage(uint32_t width, uint32_t height, uint32_t wantedWidth, uint32_t wantedHeight, uint32_t maxWidth,
    uint32_t& outWidth, uint32_t& outHeight, uint32_t zoomPercent) {
    // The scale is a fraction, so that rounding one side doesn't distort the other
    uint64_t part = width;
    uint64_t whole = width;
    if (wantedWidth > 0) {
        part = wantedWidth < width ? wantedWidth : width;
    } else if (wantedHeight > 0 && height > 0) {
        part = wantedHeight < height ? wantedHeight : height;
        whole = height;
    }
    if (whole == 0) whole = part = 1;
    uint64_t scaledWidth = width * part * zoomPercent / (whole * 100);
    uint64_t scaledHeight = height * part * zoomPercent / (whole * 100);
    if (maxWidth > 0 && scaledWidth > maxWidth) {
        scaledWidth = maxWidth;
        scaledHeight = static_cast<uint64_t>(height) * maxWidth / width;
    }
    outWidth = static_cast<uint32_t>(scaledWidth > 0 ? scaledWidth : 1);
    outHeight = static_cast<uint32_t>(scaledHeight > 0 ? scaledHeight : 1);
}

bool decodeImage(const uint8_t* data, size_t size, uint32_t width, uint32_t height, Bitmap& out) {
    const ImageInfo info = readImageInfo(data, size);
    if (decodeMemory(info) == 0 || width == 0 || height == 0 || size > 0x7FFFFFFF) return false;
    // The byte count must fit in size_t, or the allocation and the pixel writes disagree
    if (static_cast<uint64_t>(width) * height > SIZE_MAX / (info.alpha ? 4 : 2)) return false;
    const int channels = info.alpha ? 4 : 3;
    int sourceWidth = 0;
    int sourceHeight = 0;
    int found = 0;
    decoderLimit = static_cast<size_t>(decodeMemory(info));
    stbi_uc* source = stbi_load_from_memory(data, static_cast<int>(size), &sourceWidth, &sourceHeight, &found, channels);
    if (source == nullptr) return false;

    out = { nullptr, width, height, info.alpha };
    out.pixels = static_cast<uint8_t*>(allocImageMemory(out.bytes()));
    if (out.pixels != nullptr) {
        // Each pixel is the average of the source pixels that it covers
        for (uint32_t y = 0; y < height; y++) {
            const uint32_t top = static_cast<uint64_t>(y) * sourceHeight / height;
            uint32_t bottom = static_cast<uint64_t>(y + 1) * sourceHeight / height;
            if (bottom <= top) bottom = top + 1;
            for (uint32_t x = 0; x < width; x++) {
                const uint32_t left = static_cast<uint64_t>(x) * sourceWidth / width;
                uint32_t right = static_cast<uint64_t>(x + 1) * sourceWidth / width;
                if (right <= left) right = left + 1;
                uint64_t sum[4] = {};
                for (uint32_t sy = top; sy < bottom; sy++) {
                    const stbi_uc* pixel = source + (static_cast<size_t>(sy) * sourceWidth + left) * channels;
                    for (uint32_t sx = left; sx < right; sx++, pixel += channels) {
                        // Colours of transparent pixels don't count
                        const uint32_t weight = info.alpha ? pixel[3] : 1;
                        for (int c = 0; c < 3; c++) sum[c] += pixel[c] * weight;
                        sum[3] += weight;
                    }
                }
                const uint64_t count = static_cast<uint64_t>(bottom - top) * (right - left);
                const uint64_t divisor = sum[3] > 0 ? sum[3] : 1;
                const auto red = static_cast<uint8_t>(sum[0] / divisor);
                const auto green = static_cast<uint8_t>(sum[1] / divisor);
                const auto blue = static_cast<uint8_t>(sum[2] / divisor);
                const size_t index = static_cast<size_t>(y) * width + x;
                if (info.alpha) {
                    uint8_t* target = out.pixels + index * 4;
                    target[0] = blue;
                    target[1] = green;
                    target[2] = red;
                    target[3] = static_cast<uint8_t>(sum[3] / count);
                } else {
                    const uint16_t colour = static_cast<uint16_t>(((red & 0xF8) << 8) | ((green & 0xFC) << 3) | (blue >> 3));
                    memcpy(out.pixels + index * 2, &colour, 2);
                }
            }
        }
    }
    stbi_image_free(source);
    return out.pixels != nullptr;
}

}
