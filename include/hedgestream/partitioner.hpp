// The HedgeStream partitioner: balanced k-way partitioning of a hypergraph
// whose nets arrive one by one.
#pragma once

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

#include "hedgestream/affinity_sketch.hpp"
#include "hedgestream/block_loads.hpp"
#include "hedgestream/buffer_flush.hpp"
#include "hedgestream/cache_aligned.hpp"
#include "hedgestream/compiler.hpp"
#include "hedgestream/config.hpp"
#include "hedgestream/fennel_penalty.hpp"
#include "hedgestream/net_buffer.hpp"
#include "hedgestream/slot_adaptation.hpp"
#include "hedgestream/statistics.hpp"
#include "hedgestream/types.hpp"
#include "hedgestream/validation.hpp"

namespace hedgestream {

/// Usage:
///
///     Partitioner<std::uint8_t> partitioner(config);
///     for (int pass = 0; pass < passes; ++pass) {
///         partitioner.begin_pass();
///         for (each net) partitioner.add_net(net);
///         partitioner.end_pass();
///     }
///     partitioner.block_of(v);
///
/// `BlockId` stores block ids and must be able to represent the value
/// num_blocks, see dispatch.hpp. `PolicyT` is an instance of Policy.
///
/// Memory: O(n * slots + k), plus the pins of at most `buffer_capacity` nets.
template <typename BlockId, typename PolicyT = Policy<>>
class Partitioner {
public:
    using Sketch = AffinitySketch<BlockId>;

    explicit Partitioner(const Config& config)
        : config_(validated<BlockId>(config)),
          max_block_size_(static_cast<std::int64_t>(
              std::floor((1.0 + config.epsilon) *
                         std::ceil(double(config.num_vertices) / config.num_blocks)))),
          placement_cap_(config.strict_placement_cap
                             ? static_cast<std::int64_t>(
                                   std::ceil(double(config.num_vertices) / config.num_blocks))
                             : max_block_size_),
          // SpaceSaving freezes if vertices accumulate scores far beyond the
          // weight of a single update, which happens at high average degree.
          high_average_degree_(double(config.num_nets > 0 ? config.num_nets : config.num_vertices) /
                                   double(config.num_vertices) >
                               2.0 * config.num_blocks),
          base_slots_(initial_sketch_slots(config)),
          penalty_(config, max_block_size_),
          loads_(config.num_blocks, std::min<std::int64_t>(max_block_size_, config.num_vertices)),
          home_(config.num_vertices),
          sketch_(config.num_vertices),
          pins_in_block_(config.num_blocks, 0),
          cached_penalty_(config.num_blocks, 0.0),
          occupied_(config.num_blocks + 1),
          ranked_(config.num_blocks + 1),
          voters_(config.num_blocks + 1),
          flusher_(config.num_vertices, config.use_large_net_rules ? kLargeNetSize : kUnlimited) {
        for (Sketch& sketch : sketch_) sketch.reset(base_slots_);
    }

    // ─── Streaming interface ────────────────────────────────────────────

    /// Start the first or the next pass over the stream.
    void begin_pass() {
        ++pass_;
        if (pass_ > 0) prepare_next_pass();
        penalty_scale_ = penalty_.scale(pass_);
    }

    /// Process or buffer one net. Returns false if the net was skipped because
    /// it is internal to a block. Preconditions, only checked by assertions:
    /// begin_pass() has been called, and all pins are in [0, num_vertices).
    bool add_net(PinSpan net) {
        assert(pass_ >= 0 && "begin_pass() has not been called");
        assert(std::all_of(net.begin(), net.end(),
                           [this](VertexId v) { return v >= 0 && v < config_.num_vertices; }));
        if (pass_ > 0 && config_.skip_internal_nets && is_internal(net)) return false;
        if (!config_.use_buffer) {
            process_net(net);
        } else if (!process_net(net, config_.buffer_threshold)) {
            if (!buffer_.has_room_for(net)) flush_buffer();
            buffer_.append(net);
            if (buffer_.size() >= config_.buffer_capacity) flush_buffer();
        }
        return true;
    }

    /// Process all nets that are still buffered, then sweep over the vertices.
    void end_pass() {
        flush_buffer();
        sweep_vertices();
    }

    // ─── Results ────────────────────────────────────────────────────────

    VertexId num_vertices() const { return config_.num_vertices; }
    BlockIndex num_blocks() const { return config_.num_blocks; }

    /// Block of a vertex, or kUnassigned if none of its nets has been processed.
    BlockIndex block_of(VertexId v) const {
        return is_assigned(v) ? static_cast<BlockIndex>(home_[v].block) : kUnassigned;
    }

    const std::vector<std::int64_t>& block_sizes() const { return loads_.sizes(); }

    /// Size of the largest block relative to ceil(n / k), minus one.
    double imbalance() const {
        const auto ideal =
            static_cast<std::int64_t>(std::ceil(double(config_.num_vertices) / config_.num_blocks));
        const std::int64_t largest = *std::max_element(block_sizes().begin(), block_sizes().end());
        return double(largest) / double(ideal) - 1.0;
    }

    const Statistics& statistics() const { return statistics_; }
    const WorkCounters& work_counters() const { return work_; }

    /// Affinity sketch and number of processed nets of a vertex, for analysis.
    const Sketch& sketch(VertexId v) const { return sketch_[v]; }
    std::int32_t degree(VertexId v) const { return home_[v].degree; }

    /// Size of the vertex records and the main per-block arrays. Excludes the
    /// net buffer with its index, the penalty table and scratch space.
    std::size_t memory_bytes() const {
        return home_.size() * sizeof(Home) + sketch_.size() * sizeof(Sketch) +
               pins_in_block_.size() *
                   (sizeof(std::int64_t) + sizeof(std::int32_t) + sizeof(double));
    }

private:
    static constexpr BlockId kNoBlock = Sketch::kNoBlock;
    static constexpr std::int32_t kUnlimited = std::numeric_limits<std::int32_t>::max();

    // Nets with more pins vote for their plurality block only.
    static constexpr std::int32_t kPluralityNetSize = 128;
    // Nets with more pins are processed last when the buffer is flushed.
    static constexpr std::int32_t kLargeNetSize = 1024;
    // Nets on more blocks only vote for blocks with at least two of their pins.
    static constexpr std::int32_t kManyBlocks = 8;
    // Candidate blocks per net after including ties.
    static constexpr std::int32_t kMaxTiedCandidates = 8;
    // Vertices need more nets than this to follow a block their sketch misses.
    static constexpr std::int32_t kMinDegreeForNetCandidates = 5;
    // Sketch records are fetched this many pins ahead.
    static constexpr std::int32_t kPrefetchDistance = 4;

    /// Hot per-vertex state, read for every pin. It is separate from the
    /// sketch so that nets which need no sketch never touch that memory.
    struct Home {
        BlockId block = kNoBlock;
        std::uint16_t degree = 0;  // processed nets, saturating
        float credit = 0.0F;       // affinity to `block` from internal nets
    };

    /// Everything the phases of process_net() know about the current net.
    struct NetState {
        PinSpan pins;
        std::int32_t num_new = 0;       // pins that were unassigned on arrival
        std::int32_t num_occupied = 0;  // valid entries of occupied_
        std::int32_t max_pins_in_block = 0;
        std::int64_t min_block_size = 0;  // smallest block before placement

        std::int32_t num_known() const { return pins.size() - num_new; }
        bool is_internal() const { return num_new == 0 && num_occupied == 1; }
    };

    struct BlockList {
        const BlockIndex* blocks;
        std::int32_t count;
        const BlockIndex* begin() const { return blocks; }
        const BlockIndex* end() const { return blocks + count; }
    };

    /// The blocks of a net that matter for votes and moves.
    struct Candidates {
        BlockList targets;  // blocks a pin may move to
        BlockList voters;   // subset that votes: at least min_pins pins
        std::int32_t min_pins;
    };

    bool is_assigned(VertexId v) const { return home_[v].block != kNoBlock; }

    bool is_internal(PinSpan net) const {
        if (net.size() <= 1) return true;
        const BlockId block = home_[net[0]].block;
        if (block == kNoBlock) return false;
        for (const VertexId v : net)
            if (home_[v].block != block) return false;
        return true;
    }

    /// Penalty of a block with the given size in the current pass.
    HEDGESTREAM_ALWAYS_INLINE double penalty(std::int64_t block_size) const {
        return penalty_scale_ * penalty_.power(block_size);
    }

    // ─── Processing one net ─────────────────────────────────────────────

    /// Process a net, or return false without side effects if the fraction of
    /// its assigned pins is below `defer_below`. Nets with two to four pins
    /// dominate many instances; their loops are unrolled at compile time.
    bool process_net(PinSpan net, double defer_below = -1.0) {
        switch (net.size()) {
            case 2: return process_net_of_size<2>(net, defer_below);
            case 3: return process_net_of_size<3>(net, defer_below);
            case 4: return process_net_of_size<4>(net, defer_below);
            default: return process_net_of_size<0>(net, defer_below);
        }
    }

    /// kSize == 0: size known only at run time.
    template <std::int32_t kSize>
    __attribute__((hot)) bool process_net_of_size(PinSpan pins, double defer_below) {
        NetState net;
        net.pins = {pins.pins, kSize > 0 ? kSize : pins.size()};

        count_pins_per_block(net);
        if (defer_below >= 0.0 && net.pins.size() > 0 &&
            double(float(net.num_known()) / float(net.pins.size())) < defer_below) {
            clear_counts(net);
            return false;
        }
        count_degrees(net);
        ++statistics_.processed_nets;
        if constexpr (kProfile) work_.classified_pins += net.pins.size();

        if (net.is_internal()) {
            // The sketch only sees cut nets. Without the credit, home blocks
            // would look weak and lose vertices of perfectly internal clusters.
            if (PolicyT::kObjective == Objective::Connectivity && config_.use_home_credit)
                for (const VertexId v : net.pins) home_[v].credit += 1.0F;
            ++statistics_.internal_nets;
            clear_counts(net);
            return true;
        }

        cache_penalties(net);
        net.min_block_size = loads_.min_size();
        if (net.num_new > 0) place_new_vertices(net);
        update_sketches_and_move(net, select_candidates(net));
        clear_counts(net);
        return true;
    }

    HEDGESTREAM_ALWAYS_INLINE void count_pins_per_block(NetState& net) {
        for (std::int32_t i = 0; i < net.pins.size(); ++i) {
            if (i + 1 < net.pins.size()) prefetch_for_write(&home_[net.pins[i + 1]]);
            const BlockId block = home_[net.pins[i]].block;
            if (likely(block != kNoBlock)) {
                add_pin_to_block(net, static_cast<BlockIndex>(block));
            } else {
                ++net.num_new;
            }
        }
    }

    /// Returns true if this is the first pin of the net in the block.
    HEDGESTREAM_ALWAYS_INLINE bool add_pin_to_block(NetState& net, BlockIndex block) {
        const bool first = pins_in_block_[block] == 0;
        if (first) occupied_[net.num_occupied++] = block;
        const std::int32_t count = ++pins_in_block_[block];
        if (count > net.max_pins_in_block) net.max_pins_in_block = count;
        return first;
    }

    HEDGESTREAM_ALWAYS_INLINE void clear_counts(const NetState& net) {
        for (std::int32_t i = 0; i < net.num_occupied; ++i) pins_in_block_[occupied_[i]] = 0;
    }

    HEDGESTREAM_ALWAYS_INLINE void count_degrees(const NetState& net) {
        const bool needs_sketches = !net.is_internal();
        for (const VertexId v : net.pins) {
            // Overlap the cache misses on the sketches with the placement.
            if (needs_sketches) prefetch_for_write(&sketch_[v]);
            std::uint16_t& degree = home_[v].degree;
            if (likely(degree < std::numeric_limits<std::uint16_t>::max())) ++degree;
        }
    }

    HEDGESTREAM_ALWAYS_INLINE void cache_penalties(const NetState& net) {
        for (std::int32_t i = 0; i < net.num_occupied; ++i) {
            const BlockIndex block = occupied_[i];
            cached_penalty_[block] = penalty(loads_.size(block));
        }
    }

    // ─── Placement of new vertices ──────────────────────────────────────

    HEDGESTREAM_ALWAYS_INLINE void place_new_vertices(NetState& net) {
        for (const VertexId v : net.pins) {
            if (is_assigned(v)) continue;
            const BlockIndex block = block_for_new_vertex(net);
            home_[v].block = static_cast<BlockId>(block);
            loads_.increment(block);
            if (add_pin_to_block(net, block)) cached_penalty_[block] = penalty(loads_.size(block));
        }
    }

    HEDGESTREAM_ALWAYS_INLINE BlockIndex block_for_new_vertex(const NetState& net) {
        BlockIndex best = kUnassigned;
        double best_score = kWorstScore;

        for (std::int32_t i = 0; i < net.num_occupied; ++i) {
            const BlockIndex block = occupied_[i];
            if (loads_.size(block) >= placement_cap_) continue;
            const double score = double(pins_in_block_[block]) - cached_penalty_[block];
            if (score > best_score) {
                best_score = score;
                best = block;
            }
        }
        if constexpr (kProfile) {
            work_.placement_candidates += net.num_occupied;
            ++work_.placements;
        }

        // Of all blocks without pins of this net, the lightest one is best.
        const BlockIndex lightest = loads_.least_loaded();
        if (loads_.size(lightest) < placement_cap_) {
            const double score = double(pins_in_block_[lightest]) - penalty(loads_.size(lightest));
            if (score > best_score) best = lightest;
        }
        // While a vertex is unassigned, the lightest block has less than
        // ceil(n / k) vertices and thus always was a candidate. The fallback
        // only guards against scores that are not finite.
        return best != kUnassigned ? best : lightest;
    }

    // ─── Votes and moves ────────────────────────────────────────────────

    /// The first `count` blocks in descending order of pins of the current net. Ties
    /// are broken by block id, not left to the standard library: the order of equal
    /// elements in its algorithms differs between platforms.
    HEDGESTREAM_ALWAYS_INLINE const BlockIndex* rank_by_pins(BlockList blocks, std::int32_t count) {
        const auto precedes = [this](BlockIndex a, BlockIndex b) {
            const std::int32_t pins_a = pins_in_block_[a];
            const std::int32_t pins_b = pins_in_block_[b];
            return pins_a != pins_b ? pins_a > pins_b : a < b;
        };
        BlockIndex* ranked = ranked_.data();
        std::int32_t num_ranked = 0;
        for (const BlockIndex block : blocks) {
            if (num_ranked == count && !precedes(block, ranked[count - 1])) continue;
            std::int32_t rank = num_ranked < count ? num_ranked++ : count - 1;
            for (; rank > 0 && precedes(block, ranked[rank - 1]); --rank)
                ranked[rank] = ranked[rank - 1];
            ranked[rank] = block;
        }
        return ranked;
    }

    /// Restrict nets that touch many blocks to the blocks with most pins. The
    /// others hold few pins; their votes are noise that wears down the sketches.
    HEDGESTREAM_ALWAYS_INLINE Candidates select_candidates(const NetState& net) {
        const std::int32_t cap = config_.candidate_cap;
        const std::int32_t num_occupied = net.num_occupied;
        BlockList targets{occupied_.data(), num_occupied};

        if (cap > 0 && num_occupied > cap) {
            // In nets this large, the plurality block is unambiguous, further votes
            // add nothing.
            const bool plurality =
                config_.use_large_net_rules && net.pins.size() > kPluralityNetSize;
            const std::int32_t num_ranked =
                plurality ? 1 : std::min(num_occupied, std::max(cap, kMaxTiedCandidates));
            const BlockIndex* ranked = rank_by_pins(targets, num_ranked);
            std::int32_t count = plurality ? 1 : cap;
            // Do not cut arbitrarily through blocks with equal pin counts.
            while (count < num_ranked &&
                   pins_in_block_[ranked[count]] == pins_in_block_[ranked[cap - 1]])
                ++count;
            targets = {ranked, count};
        }

        if (cap == 0 || num_occupied <= kManyBlocks) return {targets, targets, 1};
        std::int32_t num_voters = 0;
        for (const BlockIndex block : targets)
            if (pins_in_block_[block] >= 2) voters_[num_voters++] = block;
        return {targets, {voters_.data(), num_voters}, 2};
    }

    HEDGESTREAM_ALWAYS_INLINE void update_sketches_and_move(const NetState& net,
                                                            const Candidates& candidates) {
        const std::int32_t size = net.pins.size();
        const float pin_weight = 1.0F / float(std::max(1, size - 1));
        const std::int32_t min_degree = pass_ > 0 && config_.min_degree_for_restream_move > 0
                                            ? config_.min_degree_for_restream_move
                                            : config_.min_degree_for_move;

        std::int32_t stride = 1;
        if constexpr (PolicyT::kSamplePins)
            if (size > config_.pin_sampling_threshold)
                stride = std::max(1, size / config_.pin_sampling_threshold);
        const float vote_scale = float(stride);

        for (std::int32_t i = 0; i < size; ++i) {
            if (i + kPrefetchDistance < size)
                prefetch_for_write(&sketch_[net.pins[i + kPrefetchDistance]]);
            const VertexId v = net.pins[i];
            if (!PolicyT::kSamplePins || i % stride == 0)
                collect_votes(net, candidates, v, pin_weight, vote_scale);
            if (home_[v].degree >= min_degree && sketch_[v].count > 1)
                move_if_better(net, candidates.targets, v, double(pin_weight));
        }
    }

    /// Add the affinity that this net gives v to the sketch of v.
    HEDGESTREAM_ALWAYS_INLINE void collect_votes(const NetState& net, const Candidates& candidates,
                                                 VertexId v, float pin_weight, float vote_scale) {
        const auto home = static_cast<BlockIndex>(home_[v].block);
        const auto vote = [&](BlockIndex block, float weight) {
            if constexpr (kProfile) ++work_.sketch_updates;
            sketch_[v].template add<PolicyT::kEviction>(static_cast<BlockId>(block), weight,
                                                        high_average_degree_);
        };

        if constexpr (PolicyT::kObjective == Objective::CutBinary) {
            if (net.num_occupied != 1) return;
            const BlockIndex block = occupied_[0];
            if (pins_in_block_[block] - (home == block) > 0) vote(block, vote_scale);
        } else {
            if constexpr (kProfile) work_.vote_candidates += candidates.voters.count;
            const float scaled_pin_weight = pin_weight * vote_scale;
            // Pins that were assigned on arrival, without v itself.
            const std::int32_t others = net.num_known() - 1;
            if (PolicyT::kObjective == Objective::CutSquared && others <= 0) return;

            for (std::int32_t i = 0; i < candidates.voters.count; ++i) {
                const BlockIndex block = candidates.voters.blocks[i];
                const std::int32_t pins = pins_in_block_[block] - (home == block);
                if (pins < candidates.min_pins) continue;
                if constexpr (PolicyT::kObjective == Objective::Connectivity) {
                    vote(block, float(pins) * scaled_pin_weight);
                } else if constexpr (PolicyT::kObjective == Objective::CutSquared) {
                    const float fraction = float(pins) / float(others);
                    vote(block, fraction * fraction * vote_scale);
                } else {
                    static_assert(PolicyT::kObjective == Objective::CutBlend);
                    float weight = float(pins) * scaled_pin_weight;
                    if (others > 0 && pins == others) weight *= config_.cut_boost;
                    vote(block, weight);
                }
            }
        }
    }

    /// Move v to the block with the best score: sketched affinity, plus the
    /// pins of this net in the block, minus the size penalty.
    HEDGESTREAM_ALWAYS_INLINE void move_if_better(const NetState& net, BlockList targets,
                                                  VertexId v, double pin_weight) {
        const Sketch& sketch = sketch_[v];
        const Home& state = home_[v];
        const auto home = static_cast<BlockIndex>(state.block);

        // The scans over the slots avoid unpredictable branches where possible.
        float home_affinity = 0.0F;
        float best_other_affinity = 0.0F;
        const std::int32_t used = sketch.count;
        for (std::int32_t slot = 0; slot < used; ++slot) {
            const float score = sketch.scores[slot];
            const bool is_home = static_cast<BlockIndex>(sketch.blocks[slot]) == home;
            const float other_score = is_home ? 0.0F : score;
            home_affinity = is_home ? score : home_affinity;
            best_other_affinity = std::max(best_other_affinity, other_score);
        }
        const double home_penalty = net_penalty(home);
        const std::int32_t other_pins_at_home = std::max(0, pins_in_block_[home] - 1);
        const double home_score = double(home_affinity) + double(state.credit) +
                                  double(other_pins_at_home) * pin_weight - home_penalty;

        // Up to rounding, no block can score more than this bound: every penalty
        // in use was taken at a size of at least min_size. As rounding can decide
        // between almost equal scores, removing this test may change partitions.
        const std::int64_t min_size = std::min(net.min_block_size, loads_.min_size());
        const double bound = double(best_other_affinity) +
                             double(net.max_pins_in_block) * pin_weight - penalty(min_size);
        if (bound <= home_score) return;

        BlockIndex best = home;
        double best_score = home_score;
        if constexpr (kProfile) work_.move_sketch_candidates += sketch.count;
        for (std::int32_t slot = 0; slot < sketch.count; ++slot) {
            const auto block = static_cast<BlockIndex>(sketch.blocks[slot]);
            if (block == home || loads_.size(block) >= max_block_size_) continue;
            const double score = double(sketch.scores[slot]) +
                                 double(pins_in_block_[block]) * pin_weight - net_penalty(block);
            if (score > best_score) {
                best_score = score;
                best = block;
            }
        }

        // Blocks of this net that the sketch does not track. For tracked blocks
        // this score is lower than the one above, so they need no exclusion.
        if (net.num_known() > 1 && state.degree > kMinDegreeForNetCandidates) {
            if constexpr (kProfile) work_.move_net_candidates += targets.count;
            for (const BlockIndex block : targets) {
                if (block == home || loads_.size(block) >= max_block_size_) continue;
                const std::int32_t pins = pins_in_block_[block];
                if (pins <= 0) continue;
                const double score = double(pins) * pin_weight - cached_penalty_[block];
                if (score > best_score) {
                    best_score = score;
                    best = block;
                }
            }
        }

        if (best == home) return;
        // Never increase the connectivity of the net at hand.
        const bool adds_block = pins_in_block_[home] > 1 && pins_in_block_[best] == 0;
        if (adds_block) return;
        move_vertex(v, best);
        ++statistics_.moves_in_passes;
    }

    /// Penalty as seen by the current net: for its own blocks, the value at the
    /// time the block was first touched by the net.
    HEDGESTREAM_ALWAYS_INLINE double net_penalty(BlockIndex block) const {
        return pins_in_block_[block] > 0 ? cached_penalty_[block] : penalty(loads_.size(block));
    }

    HEDGESTREAM_ALWAYS_INLINE void move_vertex(VertexId v, BlockIndex target) {
        Home& state = home_[v];
        sketch_[v].add_credit(state.block, state.credit);
        state.credit = 0.0F;
        loads_.decrement(static_cast<BlockIndex>(state.block));
        loads_.increment(target);
        state.block = static_cast<BlockId>(target);
    }

    // ─── Between nets and passes ────────────────────────────────────────

    void flush_buffer() {
        if (buffer_.empty()) return;
        flusher_.flush(
            buffer_, config_.flush_order, [this](VertexId v) { return is_assigned(v); },
            [this](PinSpan net) { process_net(net); });
        buffer_.clear();
    }

    /// During a pass, vertices are evaluated with incomplete sketches. Now that
    /// the sketches are complete, move every vertex to its best tracked block.
    void sweep_vertices() {
        // A vertex whose home score leads by more than the largest possible
        // penalty difference cannot move in later rounds: it is settled. The
        // difference is bounded assuming that no block shrinks below
        // `assumed_min_size`; if one does, all vertices are unsettled again.
        const auto lower_size_bound = [this] {
            const std::int64_t smallest = loads_.min_size();
            return std::max<std::int64_t>(0, smallest - std::max<std::int64_t>(2, smallest / 50));
        };
        if (config_.sweep_rounds <= 0) return;
        settled_.assign(config_.num_vertices, 0);
        std::int64_t assumed_min_size = lower_size_bound();

        for (std::int32_t round = 0; round < config_.sweep_rounds; ++round) {
            ++statistics_.sweep_rounds;
            if (loads_.min_size() < assumed_min_size) {
                settled_.assign(config_.num_vertices, 0);
                assumed_min_size = lower_size_bound();
            }
            const double max_penalty_gap =
                penalty_scale_ * (penalty_.max_power() - penalty_.power(assumed_min_size));
            const std::int64_t moved = sweep_round(max_penalty_gap);
            statistics_.moves_in_sweeps += moved;
            if (moved <= config_.num_vertices / 200) break;  // converged: at most 0.5% moved
        }
    }

    std::int64_t sweep_round(double max_penalty_gap) {
        std::int64_t moved = 0;
        for (VertexId v = 0; v < config_.num_vertices; ++v) {
            if (settled_[v]) continue;
            const Sketch& sketch = sketch_[v];
            if (!is_assigned(v) || sketch.count <= 1) {
                settled_[v] = 1;
                continue;
            }
            const BlockId home_id = home_[v].block;
            const auto home = static_cast<BlockIndex>(home_id);
            const double home_affinity = double(sketch.score_of(home_id)) + double(home_[v].credit);
            BlockIndex best = home;
            double best_score = home_affinity - penalty(loads_.size(home));
            double best_other_affinity = kWorstScore;
            for (std::int32_t slot = 0; slot < sketch.count; ++slot) {
                const auto block = static_cast<BlockIndex>(sketch.blocks[slot]);
                const auto affinity = double(sketch.scores[slot]);
                const std::int64_t size = loads_.size(block);
                const double other_affinity = block == home ? kWorstScore : affinity;
                best_other_affinity = std::max(best_other_affinity, other_affinity);
                const double score = affinity - penalty(size);
                const bool better =
                    (block != home) & (size < max_block_size_) & (score > best_score);
                best_score = better ? score : best_score;
                best = better ? block : best;
            }
            if (best != home) {
                move_vertex(v, best);
                ++moved;
            } else if (home_affinity - best_other_affinity > max_penalty_gap) {
                settled_[v] = 1;
            }
        }
        return moved;
    }

    void prepare_next_pass() {
        for (VertexId v = 0; v < config_.num_vertices; ++v) {
            Sketch& sketch = sketch_[v];
            sketch.capacity = static_cast<std::int8_t>(
                adapted_sketch_slots(config_, sketch, home_[v].degree, base_slots_));
            sketch.evictions = 0;
            if (!config_.keep_degrees) home_[v].degree = 0;
            if (config_.keep_sketches) continue;
            if (config_.sketch_decay > 0.0) sketch.decay(static_cast<float>(config_.sketch_decay));
            else sketch.clear();
        }
    }

    static constexpr double kWorstScore = -1e30;

    // ─── Data ───────────────────────────────────────────────────────────

    Config config_;
    std::int64_t max_block_size_;  // floor((1 + epsilon) * ceil(n / k))
    // New vertices only fill blocks up to this size. The slack up to
    // max_block_size_ is left to moves, which otherwise find no target.
    std::int64_t placement_cap_;
    bool high_average_degree_;
    std::int32_t base_slots_;
    std::int32_t pass_ = -1;

    FennelPenalty penalty_;
    double penalty_scale_ = 0.0;
    BlockLoads loads_;

    CacheAlignedVector<Home> home_;
    CacheAlignedVector<Sketch> sketch_;

    // Scratch of the net being processed
    std::vector<std::int32_t> pins_in_block_;  // per block, all zero between nets
    std::vector<double> cached_penalty_;       // per block, valid for occupied blocks
    std::vector<BlockIndex> occupied_;         // blocks with pins of the net
    std::vector<BlockIndex> ranked_;           // scratch of select_candidates()
    std::vector<BlockIndex> voters_;           // scratch of select_candidates()

    NetBuffer buffer_;
    BufferFlusher flusher_;
    std::vector<std::uint8_t> settled_;  // scratch of sweep_vertices()

    Statistics statistics_;
    WorkCounters work_;
};

}  // namespace hedgestream
