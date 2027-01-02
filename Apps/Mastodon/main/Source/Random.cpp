// SPDX-License-Identifier: GPL-3.0-or-later
#include "Random.h"

#include <crypt/primitives.h>

namespace mastodon {

bool secureRandom(uint8_t* out, size_t size) {
    return crypt_random(out, size) == ERROR_NONE;
}

std::string randomKey() {
    uint8_t bytes[16];
    if (!secureRandom(bytes, sizeof(bytes))) return {};
    static constexpr char hex[] = "0123456789abcdef";
    std::string key;
    for (const uint8_t byte : bytes) {
        key += hex[byte >> 4];
        key += hex[byte & 15];
    }
    return key;
}

}
