#pragma once

// Stands in for TactilityKernel, which the tests don't link: only what the parts under test use

#include <cstddef>
#include <cstdint>
#include <cstdlib>

#define MEMORY_CAPABILITY_EXTERNAL 1

struct MemoryPolicy {
    uint16_t required;
    uint16_t desired;
    size_t alignment;
};

inline void* memory_realloc_with_policy(void* memory, size_t size, const MemoryPolicy*) { return realloc(memory, size); }
inline void memory_free(void* memory) { free(memory); }
