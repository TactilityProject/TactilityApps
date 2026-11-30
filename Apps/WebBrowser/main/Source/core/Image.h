#pragma once

#include <cstddef>
#include <cstdint>

namespace web {

enum class ImageType {
    Unknown,
    Png,
    Jpeg,
};

/** What the header of an image file says, without decoding it */
struct ImageInfo {
    ImageType type = ImageType::Unknown;
    uint32_t width = 0;
    uint32_t height = 0;
    /** PNG with an alpha channel or transparent colour */
    bool alpha = false;
    /** Progressive JPEG or interlaced PNG, which take more memory to decode */
    bool progressive = false;
    bool deep = false; // 16 bits per channel
    /** JPEG with four colour components */
    bool fourComponents = false;
    /** The size of the pixel data of a PNG, which the decoder copies */
    uint32_t compressed = 0;
};

ImageInfo readImageInfo(const uint8_t* data, size_t size);

/** An upper bound of the memory that decoding takes, apart from the file itself. 0 when it can't be decoded. */
uint64_t decodeMemory(const ImageInfo& info);

/**
 * The size to show an image at: the size the page asks for (0 when it doesn't), never larger than the image
 * itself or wider than @a maxWidth, in the shape of the image. The zoom applies before the limit of @a maxWidth,
 * and can make it larger than itself.
 */
void fitImage(uint32_t width, uint32_t height, uint32_t wantedWidth, uint32_t wantedHeight, uint32_t maxWidth,
    uint32_t& outWidth, uint32_t& outHeight, uint32_t zoomPercent = 100);

/** Pixels that the display can draw: RGB565, or BGRA when there is transparency */
struct Bitmap {
    uint8_t* pixels = nullptr; // freed with freeImageMemory()
    uint32_t width = 0;
    uint32_t height = 0;
    bool alpha = false;

    size_t bytes() const { return static_cast<size_t>(width) * height * (alpha ? 4 : 2); }
};

/** Decodes a PNG or JPEG and scales it. The caller checks that decodeMemory() is available. */
bool decodeImage(const uint8_t* data, size_t size, uint32_t width, uint32_t height, Bitmap& out);

/** Memory for images: external memory on ESP32, the heap elsewhere */
void* allocImageMemory(size_t size);
void freeImageMemory(void* pointer);

}
