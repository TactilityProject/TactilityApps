// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "Canvas.h"

#include <cstddef>
#include <cstdint>
#include <memory>

namespace gfx {

/**
 * Decodes an uncompressed 24-bit or 32-bit TGA image from memory into an RGB565 Canvas.
 *
 * The common case for app art: TGA type 2, left-to-right scanlines, top-left or bottom-left
 * origin. In a 32-bit image, pixels with alpha < 128 are written as @a transparentKey; the rest
 * become opaque RGB565. This keeps the result compatible with Surface::blitTransparent() without
 * needing a second mask. Callers must choose a @a transparentKey that cannot occur in the image's
 * opaque colours after RGB565 conversion (the default 0xF81F is bright magenta); otherwise opaque
 * pixels using that exact colour would be treated as transparent.
 *
 * @return the decoded canvas, or nullptr when the data isn't a supported TGA image
 */
std::unique_ptr<Canvas> loadTga(
    const uint8_t* data,
    std::size_t size,
    uint16_t transparentKey = 0xF81F
);

/**
 * Like loadTga(), but streams the pixel rows from a file instead of requiring the whole image in
 * memory. Preferred for large atlases on devices with little internal RAM.
 */
std::unique_ptr<Canvas> loadTgaFile(
    const char* path,
    uint16_t transparentKey = 0xF81F
);

} // namespace gfx
