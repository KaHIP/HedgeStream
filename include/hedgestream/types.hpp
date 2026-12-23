// Basic index types and the non-owning view of a hyperedge.
#pragma once

#include <cstdint>

namespace hedgestream {

using VertexId = std::int32_t;
using BlockIndex = std::int32_t;

/// Returned for a vertex that has not been assigned to any block yet.
inline constexpr BlockIndex kUnassigned = -1;

/// Non-owning view of the pins of one net (hyperedge).
struct PinSpan {
    const VertexId* pins = nullptr;
    std::int32_t count = 0;

    std::int32_t size() const { return count; }
    const VertexId* begin() const { return pins; }
    const VertexId* end() const { return pins + count; }
    VertexId operator[](std::int32_t i) const { return pins[i]; }
};

}  // namespace hedgestream
