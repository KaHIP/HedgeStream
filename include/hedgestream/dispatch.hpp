// Bridges from run-time parameters to template instantiations.
#pragma once

#include <cstdint>
#include <limits>
#include <stdexcept>

#include "hedgestream/config.hpp"

namespace hedgestream {

/// Carries a type through a function argument.
template <typename T>
struct TypeTag {
    using type = T;
};

/// Call `f(TypeTag<BlockId>{})` with the narrowest block id type for
/// `num_blocks` blocks; the largest value of the type means "no block".
template <typename F>
decltype(auto) with_block_id_type(BlockIndex num_blocks, F&& f) {
    if (num_blocks <= std::numeric_limits<std::uint8_t>::max()) return f(TypeTag<std::uint8_t>{});
    if (num_blocks <= std::numeric_limits<std::uint16_t>::max()) return f(TypeTag<std::uint16_t>{});
    return f(TypeTag<std::int32_t>{});
}

/// Call `f(TypeTag<Policy<objective>>{})`.
template <typename F>
decltype(auto) with_objective_policy(Objective objective, F&& f) {
    switch (objective) {
        case Objective::Connectivity: return f(TypeTag<Policy<Objective::Connectivity>>{});
        case Objective::CutSquared: return f(TypeTag<Policy<Objective::CutSquared>>{});
        case Objective::CutBinary: return f(TypeTag<Policy<Objective::CutBinary>>{});
        case Objective::CutBlend: return f(TypeTag<Policy<Objective::CutBlend>>{});
    }
    throw std::invalid_argument("unknown objective");
}

}  // namespace hedgestream
