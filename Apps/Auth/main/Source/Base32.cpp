// SPDX-License-Identifier: GPL-3.0-or-later
#include "Base32.h"

namespace auth {

bool decodeBase32(const char* text, uint8_t* out, size_t capacity, size_t& length) {
    length = 0;
    uint32_t buffer = 0;
    int bits = 0;
    size_t symbols = 0;
    bool padded = false;
    for (const char* p = text; *p != '\0'; p++) {
        const char c = *p;
        if (c == ' ' || c == '-') continue;
        if (c == '=') {
            padded = true;
            continue;
        }
        if (padded) return false;
        int value;
        if (c >= 'A' && c <= 'Z') value = c - 'A';
        else if (c >= 'a' && c <= 'z') value = c - 'a';
        else if (c >= '2' && c <= '7') value = c - '2' + 26;
        else return false;
        buffer = (buffer << 5) | static_cast<uint32_t>(value);
        bits += 5;
        symbols++;
        if (bits >= 8) {
            bits -= 8;
            if (length == capacity) return false;
            out[length++] = static_cast<uint8_t>(buffer >> bits);
        }
    }
    const size_t rest = symbols % 8;
    return length > 0 && rest != 1 && rest != 3 && rest != 6;
}

}
