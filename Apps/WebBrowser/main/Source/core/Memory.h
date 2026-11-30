#pragma once

#include <cstddef>
#include <cstdlib>
#include <string>
#include <vector>

#ifdef ESP_PLATFORM
#include <tactility/memory.h>
#endif

namespace web {

/**
 * Allocates in external memory when the device has it. Plain new and malloc keep small allocations in internal
 * memory, which networking and the system need, and a page consists of many small ones.
 */
template <typename T>
struct ExternalAllocator {
    using value_type = T;

    ExternalAllocator() = default;
    template <typename U>
    ExternalAllocator(const ExternalAllocator<U>&) {}

    T* allocate(size_t count) {
#ifdef ESP_PLATFORM
        const MemoryPolicy policy = { 0, MEMORY_CAPABILITY_EXTERNAL, 0 };
        void* memory = memory_alloc_with_policy(count * sizeof(T), &policy);
#else
        void* memory = malloc(count * sizeof(T));
#endif
        // Apps have no exceptions and containers can't take NULL: running out aborts, as with new
        if (memory == nullptr) abort();
        return static_cast<T*>(memory);
    }

    void deallocate(T* memory, size_t) {
#ifdef ESP_PLATFORM
        memory_free(memory);
#else
        free(memory);
#endif
    }

    bool operator==(const ExternalAllocator&) const { return true; }
    // Not synthesised from == before C++20, which the PC builds don't use
    bool operator!=(const ExternalAllocator&) const { return false; }
};

using String = std::basic_string<char, std::char_traits<char>, ExternalAllocator<char>>;

template <typename T>
using Vector = std::vector<T, ExternalAllocator<T>>;

inline String toString(const std::string& text) { return String(text.data(), text.size()); }
inline std::string toStd(const String& text) { return std::string(text.data(), text.size()); }

}
