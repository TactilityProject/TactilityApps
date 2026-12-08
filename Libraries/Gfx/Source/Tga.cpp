// SPDX-License-Identifier: Apache-2.0
#include <gfx/Tga.h>

#include <cstdio>
#include <memory>
#include <vector>

namespace gfx {

namespace {

constexpr std::size_t HEADER_SIZE = 18;

struct TgaHeader {
    int width = 0;
    int height = 0;
    int bytesPerPixel = 0;
    int alphaBits = 0;
    std::size_t pixelOffset = 0;
    bool topLeft = false;
};

uint16_t read16(const uint8_t* data) {
    return static_cast<uint16_t>(data[0] | (data[1] << 8));
}

uint16_t rgb888To565(uint8_t r, uint8_t g, uint8_t b) {
    return static_cast<uint16_t>(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

bool parseHeader(const uint8_t* header, TgaHeader& out) {
    if (header[1] != 0 || header[2] != 2) {
        return false; // colour-mapped or RLE/compressed TGA is not supported
    }

    out.width = read16(header + 12);
    out.height = read16(header + 14);
    const int bitsPerPixel = header[16];
    const uint8_t descriptor = header[17];
    if (out.width <= 0 || out.height <= 0 || (bitsPerPixel != 24 && bitsPerPixel != 32)) {
        return false;
    }
    if ((descriptor & 0x10) != 0) {
        return false; // right-to-left scanlines are not supported
    }

    out.bytesPerPixel = bitsPerPixel / 8;
    out.alphaBits = descriptor & 0x0F;
    out.pixelOffset = HEADER_SIZE + header[0];
    out.topLeft = (descriptor & 0x20) != 0;
    return true;
}

void writeRow(
    Surface& surface,
    const uint8_t* row,
    int width,
    int bytesPerPixel,
    int alphaBits,
    int destinationY,
    uint16_t transparentKey
) {
    for (int x = 0; x < width; x++) {
        const uint8_t* pixel = row + static_cast<std::size_t>(x) * bytesPerPixel;
        const uint8_t alpha = (bytesPerPixel == 4 && alphaBits > 0) ? pixel[3] : 255;
        if (alpha >= 128) {
            surface.pixel(x, destinationY, rgb888To565(pixel[2], pixel[1], pixel[0]));
        }
    }
}

} // namespace

std::unique_ptr<Canvas> loadTga(const uint8_t* data, std::size_t size, uint16_t transparentKey) {
    if (data == nullptr || size < HEADER_SIZE) {
        return nullptr;
    }
    TgaHeader header;
    if (!parseHeader(data, header)) {
        return nullptr;
    }

    const std::size_t rowBytes = static_cast<std::size_t>(header.width) * header.bytesPerPixel;
    if (header.pixelOffset > size || rowBytes > size ||
        static_cast<std::size_t>(header.height) > (size - header.pixelOffset) / rowBytes) {
        return nullptr;
    }

    auto canvas = std::make_unique<Canvas>(header.width, header.height, DISPLAY_COLOR_FORMAT_RGB565);
    if (!canvas->valid()) {
        return nullptr;
    }
    Surface& surface = canvas->surface();
    surface.clear(transparentKey);

    for (int y = 0; y < header.height; y++) {
        const int sourceY = header.topLeft ? y : (header.height - 1 - y);
        const uint8_t* row = data + header.pixelOffset + static_cast<std::size_t>(sourceY) * rowBytes;
        writeRow(surface, row, header.width, header.bytesPerPixel, header.alphaBits, y, transparentKey);
    }
    return canvas;
}

std::unique_ptr<Canvas> loadTgaFile(const char* path, uint16_t transparentKey) {
    if (path == nullptr) {
        return nullptr;
    }
    FILE* file = fopen(path, "rb");
    if (file == nullptr) {
        return nullptr;
    }

    uint8_t headerBytes[HEADER_SIZE] = {};
    if (fread(headerBytes, 1, sizeof(headerBytes), file) != sizeof(headerBytes)) {
        fclose(file);
        return nullptr;
    }
    TgaHeader header;
    if (!parseHeader(headerBytes, header)) {
        fclose(file);
        return nullptr;
    }

    auto canvas = std::make_unique<Canvas>(header.width, header.height, DISPLAY_COLOR_FORMAT_RGB565);
    if (!canvas->valid()) {
        fclose(file);
        return nullptr;
    }
    Surface& surface = canvas->surface();
    surface.clear(transparentKey);

    const std::size_t rowBytes = static_cast<std::size_t>(header.width) * header.bytesPerPixel;
    std::vector<uint8_t> row(rowBytes);
    for (int y = 0; y < header.height; y++) {
        const int sourceY = header.topLeft ? y : (header.height - 1 - y);
        const long offset = static_cast<long>(header.pixelOffset + static_cast<std::size_t>(sourceY) * rowBytes);
        if (fseek(file, offset, SEEK_SET) != 0 || fread(row.data(), 1, rowBytes, file) != rowBytes) {
            fclose(file);
            return nullptr;
        }
        writeRow(surface, row.data(), header.width, header.bytesPerPixel, header.alphaBits, y, transparentKey);
    }

    fclose(file);
    return canvas;
}

} // namespace gfx
