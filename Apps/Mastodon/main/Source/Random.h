// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace mastodon {

/** Fills @a out with cryptographically secure random bytes. @return false when no secure source is available. */
bool secureRandom(uint8_t* out, size_t size);
/** 32 random hex digits, or empty when no secure source is available */
std::string randomKey();

}
