// SPDX-License-Identifier: GPL-3.0-or-later
#include "TerminalFilter.h"

namespace ssh_app {

namespace {

/** @return the size of the valid UTF-8 character at the start of `text`, or 0 */
size_t characterSize(const uint8_t* text, size_t size) {
    const uint8_t first = text[0];
    if (first < 0x80) return 1;
    size_t length;
    uint8_t low = 0x80, high = 0xbf;
    if (first >= 0xc2 && first <= 0xdf) {
        length = 2;
    } else if (first >= 0xe0 && first <= 0xef) {
        length = 3;
        if (first == 0xe0) low = 0xa0;
        if (first == 0xed) high = 0x9f;
    } else if (first >= 0xf0 && first <= 0xf4) {
        length = 4;
        if (first == 0xf0) low = 0x90;
        if (first == 0xf4) high = 0x8f;
    } else {
        return 0;
    }
    if (length > size || text[1] < low || text[1] > high) return 0;
    for (size_t i = 2; i < length; i++) {
        if ((text[i] & 0xc0) != 0x80) return 0;
    }
    return length;
}

}

bool EscapeFilter::process(const uint8_t* data, size_t size, Buffer& out) {
    for (size_t i = 0; i < size; i++) {
        const uint8_t c = data[i];
        if (tilde) {
            tilde = false;
            if (c == '.') return false;
            out.append("~", 1);
            if (c == '~') {
                lineStart = false;
                continue;
            }
        } else if (lineStart && c == '~') {
            tilde = true;
            continue;
        }
        out.append(&c, 1);
        lineStart = c == '\r' || c == '\n';
    }
    return true;
}

void LineFeedFilter::process(const uint8_t* data, size_t size, Buffer& out) {
    size_t start = 0;
    for (size_t i = 0; i < size; i++) {
        const bool paired = i > 0 ? data[i - 1] == '\r' : afterReturn;
        if (data[i] == '\n' && !paired) {
            out.append(data + start, i - start);
            out.append("\x1b" "D", 2);
            start = i + 1;
        }
    }
    out.append(data + start, size - start);
    if (size > 0) afterReturn = data[size - 1] == '\r';
}

void sanitize(const uint8_t* text, size_t size, char* out, size_t outSize) {
    size_t used = 0;
    for (size_t i = 0; i < size;) {
        const uint8_t c = text[i];
        const size_t length = characterSize(text + i, size - i);
        const bool c0 = (c < 0x20 && c != '\n') || c == 0x7f;
        const bool c1 = length == 2 && c == 0xc2 && text[i + 1] <= 0x9f;
        if (length == 0 || c0 || c1) {
            i += length == 0 ? 1 : length;
            continue;
        }
        if (used + length >= outSize) break;
        memcpy(out + used, text + i, length);
        used += length;
        i += length;
    }
    out[used] = '\0';
}

}
