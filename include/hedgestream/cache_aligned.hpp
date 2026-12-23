// Vector whose storage starts at a cache-line boundary.
#pragma once

#include <cstddef>
#include <new>
#include <vector>

namespace hedgestream {

inline constexpr std::size_t kCacheLineBytes = 64;

/// Large std::allocator blocks start 16 bytes into a page, which makes every
/// other 32-byte record straddle two cache lines. This allocator avoids that.
template <typename T>
struct CacheAlignedAllocator {
    using value_type = T;

    CacheAlignedAllocator() = default;
    template <typename U>
    CacheAlignedAllocator(const CacheAlignedAllocator<U>& /*other*/) {}

    T* allocate(std::size_t count) {
        return static_cast<T*>(
            ::operator new(count * sizeof(T), std::align_val_t{kCacheLineBytes}));
    }
    void deallocate(T* pointer, std::size_t /*count*/) {
        ::operator delete(pointer, std::align_val_t{kCacheLineBytes});
    }

    friend bool operator==(const CacheAlignedAllocator&, const CacheAlignedAllocator&) {
        return true;
    }
    friend bool operator!=(const CacheAlignedAllocator&, const CacheAlignedAllocator&) {
        return false;
    }
};

template <typename T>
using CacheAlignedVector = std::vector<T, CacheAlignedAllocator<T>>;

}  // namespace hedgestream
