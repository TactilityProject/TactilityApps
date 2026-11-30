#include "LexborMemory.h"

#include <lexbor/core/base.h>
#include <lexbor/core/lexbor.h>
#include <tactility/memory.h>

#include <cstdint>
#include <cstring>

namespace web {

namespace {

// Holds the size of the allocation, and keeps what follows aligned for any type
constexpr size_t HEADER = alignof(max_align_t) > sizeof(size_t) ? alignof(max_align_t) : sizeof(size_t);

size_t used = 0;

// External memory is preferred, not required: devices without it use internal memory
const MemoryPolicy POLICY = { 0, MEMORY_CAPABILITY_EXTERNAL, 0 };

// Unlike ExternalAllocator, running out returns NULL: Lexbor handles that
void* resize(void* memory, size_t size) {
    if (size > SIZE_MAX - HEADER) return nullptr;
    auto* block = memory != nullptr ? static_cast<char*>(memory) - HEADER : nullptr;
    size_t previous = 0;
    if (block != nullptr) memcpy(&previous, block, sizeof(previous));
    auto* result = static_cast<char*>(memory_realloc_with_policy(block, size + HEADER, &POLICY));
    if (result == nullptr) return nullptr;
    memcpy(result, &size, sizeof(size));
    used = used - previous + size;
    return result + HEADER;
}

void* allocate(size_t size) {
    return resize(nullptr, size);
}

void* allocateZeroed(size_t count, size_t size) {
    if (size != 0 && count > SIZE_MAX / size) return nullptr;
    void* memory = resize(nullptr, count * size);
    if (memory != nullptr) memset(memory, 0, count * size);
    return memory;
}

void release(void* memory) {
    if (memory == nullptr) return;
    char* block = static_cast<char*>(memory) - HEADER;
    size_t size = 0;
    memcpy(&size, block, sizeof(size));
    used -= size;
    memory_free(block);
}

}

void setupLexborMemory() {
    lexbor_memory_setup(allocate, resize, allocateZeroed, release);
}

size_t lexborMemoryUsed() {
    return used;
}

}
