// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "Buffer.h"

namespace ssh_app {

void putByte(Buffer& out, uint8_t value);
void putU32(Buffer& out, uint32_t value);
void putString(Buffer& out, const void* data, size_t size);
void putString(Buffer& out, const char* text);
/** Encodes a big-endian unsigned number as an SSH mpint */
void putMpint(Buffer& out, const uint8_t* data, size_t size);

/** Bounds checked reader. After the first failed read, ok() is false and reads return empty values. */
class Reader {
    const uint8_t* cursor;
    size_t left;
    bool healthy = true;

public:
    Reader(const void* data, size_t size) : cursor(static_cast<const uint8_t*>(data)), left(size) {}

    uint8_t byte();
    uint32_t u32();
    const uint8_t* raw(size_t size);
    const uint8_t* string(size_t* outSize);
    bool stringEquals(const char* text);
    size_t remaining() const { return left; }
    bool ok() const { return healthy; }
};

/** @return true when the comma separated `list` contains `name` */
bool nameListContains(const uint8_t* list, size_t size, const char* name);

}
