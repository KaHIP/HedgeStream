// Counters collected while partitioning.
#pragma once

#include <cstdint>

namespace hedgestream {

struct Statistics {
    std::int64_t moves_in_passes = 0;  ///< vertex moves while nets were streamed
    std::int64_t moves_in_sweeps = 0;  ///< vertex moves made by the sketch sweep
    std::int32_t sweep_rounds = 0;     ///< sweep rounds over all passes
    std::int64_t internal_nets = 0;    ///< nets that took the internal-net shortcut
    std::int64_t processed_nets = 0;   ///< nets processed, deferred nets counted once
};

#ifdef HEDGESTREAM_PROFILE
inline constexpr bool kProfile = true;
#else
inline constexpr bool kProfile = false;
#endif

/// Deterministic, load-invariant work counters. They stay zero unless the code
/// is compiled with HEDGESTREAM_PROFILE.
struct WorkCounters {
    std::uint64_t classified_pins = 0;
    std::uint64_t placement_candidates = 0;
    std::uint64_t placements = 0;
    std::uint64_t vote_candidates = 0;
    std::uint64_t sketch_updates = 0;
    std::uint64_t move_sketch_candidates = 0;
    std::uint64_t move_net_candidates = 0;
};

}  // namespace hedgestream
