// SPDX-License-Identifier: GPL-3.0-or-later
#include "Wire.h"

namespace ssh_app {

void putByte(Buffer& out, uint8_t value) {
    out.append(&value, 1);
}

void putU32(Buffer& out, uint32_t value) {
    const uint8_t bytes[] = {
        static_cast<uint8_t>(value >> 24),
        static_cast<uint8_t>(value >> 16),
        static_cast<uint8_t>(value >> 8),
        static_cast<uint8_t>(value)
    };
    out.append(bytes, sizeof(bytes));
}

void putString(Buffer& out, const void* data, size_t size) {
    putU32(out, static_cast<uint32_t>(size));
    out.append(data, size);
}

void putString(Buffer& out, const char* text) {
    putString(out, text, strlen(text));
}

void putMpint(Buffer& out, const uint8_t* data, size_t size) {
    while (size > 0 && *data == 0) {
        data++;
        size--;
    }
    const bool pad = size > 0 && (data[0] & 0x80) != 0;
    putU32(out, static_cast<uint32_t>(size + (pad ? 1 : 0)));
    if (pad) putByte(out, 0);
    out.append(data, size);
}

const uint8_t* Reader::raw(size_t size) {
    if (!healthy || size > left) {
        healthy = false;
        return nullptr;
    }
    const uint8_t* start = cursor;
    cursor += size;
    left -= size;
    return start;
}

uint8_t Reader::byte() {
    const uint8_t* p = raw(1);
    return p == nullptr ? 0 : *p;
}

uint32_t Reader::u32() {
    const uint8_t* p = raw(4);
    if (p == nullptr) return 0;
    return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) | (static_cast<uint32_t>(p[2]) << 8) | p[3];
}

const uint8_t* Reader::string(size_t* outSize) {
    const uint32_t size = u32();
    const uint8_t* start = raw(size);
    *outSize = healthy ? size : 0;
    return start;
}

bool Reader::stringEquals(const char* text) {
    size_t size;
    const uint8_t* value = string(&size);
    return healthy && size == strlen(text) && (size == 0 || memcmp(value, text, size) == 0);
}

bool nameListContains(const uint8_t* list, size_t size, const char* name) {
    const size_t nameSize = strlen(name);
    size_t start = 0;
    for (size_t i = 0; i <= size; i++) {
        if (i == size || list[i] == ',') {
            if (i - start == nameSize && nameSize > 0 && memcmp(list + start, name, nameSize) == 0) return true;
            start = i + 1;
        }
    }
    return false;
}

}
