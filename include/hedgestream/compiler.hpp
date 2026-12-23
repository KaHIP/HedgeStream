// Compiler-specific hints used by the streaming kernel (GCC and Clang).
#pragma once

#define HEDGESTREAM_ALWAYS_INLINE inline __attribute__((always_inline))
#define HEDGESTREAM_COLD __attribute__((noinline, cold))

namespace hedgestream {

HEDGESTREAM_ALWAYS_INLINE bool likely(bool condition) {
    return __builtin_expect(condition, 1);
}

/// Prefetch a record that will be modified soon.
HEDGESTREAM_ALWAYS_INLINE void prefetch_for_write(const void* address) {
    __builtin_prefetch(address, 1, 1);
}

/// Prefetch a record that will only be read.
HEDGESTREAM_ALWAYS_INLINE void prefetch_for_read(const void* address) {
    __builtin_prefetch(address, 0, 1);
}

}  // namespace hedgestream
