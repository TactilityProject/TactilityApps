// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#if __has_include(<tactility/memory.h>)
#include <tactility/memory.h>
#endif

namespace ssh_app {

inline void* allocate(size_t size) {
#if __has_include(<tactility/memory.h>)
    constexpr MemoryPolicy policy = { .required = 0, .desired = MEMORY_CAPABILITY_EXTERNAL, .alignment = 0 };
    return memory_alloc_with_policy(size, &policy);
#else
    return malloc(size);
#endif
}

inline void release(void* pointer) {
#if __has_include(<tactility/memory.h>)
    memory_free(pointer);
#else
    free(pointer);
#endif
}

/** Growable byte buffer that is wiped when freed. A failed allocation makes ok() false. */
class Buffer {
    uint8_t* bytes = nullptr;
    size_t length = 0;
    size_t capacity = 0;
    bool healthy = true;

public:
    Buffer() = default;
    Buffer(const Buffer&) = delete;
    Buffer& operator=(const Buffer&) = delete;
    ~Buffer() {
        if (bytes != nullptr) {
            wipe(bytes, capacity);
            release(bytes);
        }
    }

    static void wipe(void* pointer, size_t size) {
        volatile uint8_t* p = static_cast<uint8_t*>(pointer);
        while (size-- > 0) *p++ = 0;
    }

    uint8_t* data() { return bytes; }
    const uint8_t* data() const { return bytes; }
    size_t size() const { return length; }
    bool ok() const { return healthy; }
    void clear() { length = 0; healthy = true; }

    /** @return a pointer to `count` new bytes at the end, or nullptr */
    uint8_t* extend(size_t count) {
        if (!healthy) return nullptr;
        if (length + count > capacity || bytes == nullptr) {
            size_t wanted = capacity == 0 ? 256 : capacity;
            while (wanted < length + count) wanted *= 2;
            auto* grown = static_cast<uint8_t*>(allocate(wanted));
            if (grown == nullptr) {
                healthy = false;
                return nullptr;
            }
            if (bytes != nullptr) {
                memcpy(grown, bytes, length);
                wipe(bytes, capacity);
                release(bytes);
            }
            bytes = grown;
            capacity = wanted;
        }
        uint8_t* start = bytes + length;
        length += count;
        return start;
    }

    void append(const void* source, size_t count) {
        if (count == 0) return;
        uint8_t* target = extend(count);
        if (target != nullptr) memcpy(target, source, count);
    }

    void assign(const void* source, size_t count) {
        clear();
        append(source, count);
    }

    void consume(size_t count) {
        memmove(bytes, bytes + count, length - count);
        length -= count;
    }
};

}
