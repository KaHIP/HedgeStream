// Per-vertex sketch capacity for the next pass.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "hedgestream/affinity_sketch.hpp"
#include "hedgestream/config.hpp"

namespace hedgestream {

/// Slots every vertex starts with.
inline std::int32_t initial_sketch_slots(const Config& config) {
    if (config.slot_adaptation == SlotAdaptation::BlockCount) {
        const std::int32_t slots = std::min(config.max_adaptive_slots, config.num_blocks - 1);
        return std::clamp(slots, 1, kMaxSketchSlots);
    }
    return std::min(config.sketch_slots, kMaxSketchSlots);
}

/// Capacity of `sketch` for the next pass, given the number of nets its vertex
/// had in the last one. `base` is the result of initial_sketch_slots().
template <typename BlockId>
std::int32_t adapted_sketch_slots(const Config& config, const AffinitySketch<BlockId>& sketch,
                                  std::int32_t degree, std::int32_t base) {
    const std::int32_t limit = std::min(kMaxSketchSlots, config.max_adaptive_slots);
    const std::int32_t current = sketch.capacity;
    const bool full = sketch.count >= current;
    const auto grow_if_full = [&] {
        return full && current < limit ? std::min(current + 2, limit) : current;
    };

    switch (config.slot_adaptation) {
        case SlotAdaptation::None:
        case SlotAdaptation::BlockCount: return current;
        case SlotAdaptation::DegreeProportional:
            return std::min(std::max(base, degree / config.degree_per_slot), limit);
        case SlotAdaptation::FillLevel: return grow_if_full();
        case SlotAdaptation::EvictionSqrt: {
            // Sketches of vertices with very few nets are dominated by noise.
            if (degree <= 3 || sketch.evictions == 0) return current;
            const auto extra = static_cast<std::int32_t>(std::sqrt(double(sketch.evictions)));
            return std::min(base + extra, limit);
        }
        case SlotAdaptation::EvictionRate: {
            if (degree <= 3 || sketch.evictions == 0) return current;
            const double rate = double(sketch.evictions) / double(degree);
            const auto extra = static_cast<std::int32_t>(rate * 6.0);
            return std::min(base + std::min(extra, limit - base), limit);
        }
        case SlotAdaptation::FillOrEvictions: {
            const bool evicts_often = sketch.evictions > degree / 2;
            if (degree <= 4 || !(full || evicts_often) || current >= limit) return current;
            return std::min(current + (full ? 2 : 1), limit);
        }
        case SlotAdaptation::FullForLowDegree:
            if (degree <= config.degree_per_slot) return std::min(limit, config.num_blocks - 1);
            return grow_if_full();
    }
    return current;
}

}  // namespace hedgestream
