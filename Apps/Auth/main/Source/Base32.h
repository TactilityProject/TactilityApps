// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace auth {

/**
 * RFC 4648 Base32. Accepts lower case, spaces, hyphens and missing padding.
 * @return false on an invalid or empty input, or when the output doesn't fit
 */
bool decodeBase32(const char* text, uint8_t* out, size_t capacity, size_t& length);

}
