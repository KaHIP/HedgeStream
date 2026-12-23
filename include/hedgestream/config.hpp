// Run-time configuration and compile-time policy of the partitioner.
#pragma once

#include <cstdint>

#include "hedgestream/types.hpp"

namespace hedgestream {

/// What a net contributes to the affinity between a pin and a block that holds
/// `co` of the net's other pins.
enum class Objective {
    Connectivity,  ///< co / (|e| - 1); optimises the (lambda - 1) metric
    CutSquared,    ///< (co / assigned other pins)^2; optimises the cut-net metric
    CutBinary,     ///< 1, and only if the net touches a single block
    CutBlend,      ///< the connectivity weight, boosted if the net could become internal
};

/// What the affinity sketch does when a new block arrives and all slots are taken.
enum class EvictionRule {
    MisraGries,   ///< decrement every slot by the new weight, drop exhausted slots
    SpaceSaving,  ///< replace the weakest slot if the new weight exceeds it
};

/// Order in which a full net buffer is processed.
enum class FlushOrder {
    Incremental,  ///< always take the net with the largest assigned pin fraction
    SortedOnce,   ///< rank the nets once when the flush starts
};

/// How the number of sketch slots of a vertex is adapted between passes.
enum class SlotAdaptation {
    None,                ///< every vertex keeps `sketch_slots`
    DegreeProportional,  ///< one slot per `degree_per_slot` incident nets
    FillLevel,           ///< two more slots once the sketch is full
    BlockCount,          ///< min(k - 1, max_adaptive_slots) for every vertex
    EvictionSqrt,        ///< sqrt(evictions) additional slots
    EvictionRate,        ///< additional slots proportional to evictions / degree
    FillOrEvictions,     ///< more slots if the sketch is full or evicts often
    FullForLowDegree,    ///< k - 1 slots up to degree `degree_per_slot`, FillLevel above
};

/// Parameters of one partitioning run. The defaults are the recommended
/// configuration; only the instance description has to be filled in.
///
/// Experimental parameters, not accessible from the command line: gamma,
/// temper_alpha, min_degree_for_move, min_degree_for_restream_move, sketch_decay,
/// keep_degrees, cut_boost, and some values of SlotAdaptation.
struct Config {
    // Instance
    VertexId num_vertices = 0;
    BlockIndex num_blocks = 0;
    std::int64_t num_nets = 0;  ///< (estimated) number of nets, 0 = assume num_vertices

    // Balance and penalty
    double epsilon = 0.03;             ///< blocks hold at most (1 + epsilon) * ceil(n / k) vertices
    double gamma = 1.5;                ///< exponent of the Fennel size penalty
    bool temper_alpha = true;          ///< strengthen the penalty by 30% per additional pass
    bool strict_placement_cap = true;  ///< place new vertices only up to ceil(n / k)

    // Affinity sketch
    std::int32_t sketch_slots = 5;    ///< tracked blocks per vertex (at most kMaxSketchSlots)
    bool use_home_credit = true;      ///< internal nets strengthen the home block of their pins
    std::int32_t candidate_cap = 2;   ///< blocks per net that receive votes, 0 = all
    bool use_large_net_rules = true;  ///< simplified treatment of nets with > 128 / > 1024 pins

    // Vertex moves
    std::int32_t min_degree_for_move = 2;  ///< nets seen before a vertex may move
    /// Same for passes after the first, 0 = no override.
    std::int32_t min_degree_for_restream_move = 0;
    std::int32_t sweep_rounds = 20;  ///< maximum sweep rounds after each pass, 0 = off

    // Net buffer
    bool use_buffer = true;                ///< defer nets with few assigned pins
    std::int32_t buffer_capacity = 16384;  ///< buffered nets that trigger a flush
    double buffer_threshold = 0.7;         ///< assigned pin fraction below which a net is deferred
    FlushOrder flush_order = FlushOrder::Incremental;

    // Restreaming
    bool skip_internal_nets = true;  ///< ignore nets inside one block from the second pass on
    bool keep_sketches = true;       ///< accumulate sketches over all passes
    double sketch_decay = 0.0;       ///< if sketches are not kept: factor applied to old scores
    bool keep_degrees = false;       ///< do not restart the degree counters in each pass
    SlotAdaptation slot_adaptation = SlotAdaptation::None;
    std::int32_t max_adaptive_slots = 5;  ///< upper bound for adapted slot counts
    std::int32_t degree_per_slot = 5;     ///< see SlotAdaptation

    // Parameters of specific policies
    float cut_boost = 2.0F;  ///< Objective::CutBlend: factor for near-internal nets
    /// Policy::kSamplePins: sample nets with more pins
    std::int32_t pin_sampling_threshold = 32;
};

/// Decisions of the innermost loops that are fixed at compile time.
template <Objective kObjectiveValue = Objective::Connectivity,
          EvictionRule kEvictionValue = EvictionRule::MisraGries, bool kSamplePinsValue = false>
struct Policy {
    static constexpr Objective kObjective = kObjectiveValue;
    static constexpr EvictionRule kEviction = kEvictionValue;
    /// Only every (|e| / pin_sampling_threshold)-th pin of a large net is sketched.
    static constexpr bool kSamplePins = kSamplePinsValue;
};

}  // namespace hedgestream
