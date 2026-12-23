// Checks of user-provided parameters.
#pragma once

#include <cstdint>
#include <limits>
#include <stdexcept>

#include "hedgestream/config.hpp"

namespace hedgestream {

/// Throw std::invalid_argument if a parameter is out of range.
inline void validate(const Config& config) {
    const auto require = [](bool condition, const char* message) {
        if (!condition) throw std::invalid_argument(message);
    };
    require(config.num_vertices >= 1, "the hypergraph must have at least one vertex");
    require(config.num_blocks >= 1, "the number of blocks must be positive");
    require(config.num_nets >= 0, "the number of nets must not be negative");
    require(config.epsilon >= 0.0 && config.epsilon <= 1e6, "epsilon must be in [0, 1e6]");
    // The limit keeps the penalties of large blocks finite.
    require(config.gamma >= 1.0 && config.gamma <= 10.0, "gamma must be in [1, 10]");
    require(config.sketch_slots >= 0, "the number of sketch slots must not be negative");
    require(config.candidate_cap >= 0, "the candidate cap must not be negative");
    require(config.buffer_capacity >= 0, "the buffer capacity must not be negative");
    require(config.max_adaptive_slots >= 1, "max_adaptive_slots must be positive");
    require(config.degree_per_slot >= 1, "degree_per_slot must be positive");
    require(config.pin_sampling_threshold >= 1, "pin_sampling_threshold must be positive");
}

/// Same, and check that `BlockId` can represent all blocks and "no block".
template <typename BlockId>
const Config& validated(const Config& config) {
    validate(config);
    if (static_cast<std::uint64_t>(config.num_blocks) >
        static_cast<std::uint64_t>(std::numeric_limits<BlockId>::max()))
        throw std::invalid_argument("too many blocks for the chosen block id type");
    return config;
}

}  // namespace hedgestream
