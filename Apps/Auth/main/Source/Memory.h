// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <stddef.h>
#include <stdlib.h>

#include <new>

#include <monocypher.h>

#if __has_include(<tactility/memory.h>)
#include <tactility/memory.h>
#endif

namespace auth {

/** Prefers external RAM. */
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

/** Heap bytes that are wiped when freed. data() is nullptr when the allocation failed. */
class SecureBytes {
    uint8_t* bytes;
    size_t length;

public:
    explicit SecureBytes(size_t size) : bytes(static_cast<uint8_t*>(allocate(size == 0 ? 1 : size))), length(size) {}
    ~SecureBytes() {
        if (bytes == nullptr) return;
        crypto_wipe(bytes, length);
        release(bytes);
    }
    SecureBytes(const SecureBytes&) = delete;
    SecureBytes& operator=(const SecureBytes&) = delete;

    uint8_t* data() const { return bytes; }
    size_t size() const { return length; }
};

}
