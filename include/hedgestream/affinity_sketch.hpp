// Fixed-capacity sketch of the blocks a vertex is most strongly connected to.
#pragma once

#include <cstdint>
#include <limits>

#if defined(__SSE2__)
#include <emmintrin.h>
#endif

#include "hedgestream/compiler.hpp"
#include "hedgestream/config.hpp"
#include "hedgestream/types.hpp"

// Slots reserved in every sketch. Raise it (e.g. -DHEDGESTREAM_MAX_SKETCH_SLOTS=8)
// to study larger sketches; the memory per vertex grows accordingly.
#ifndef HEDGESTREAM_MAX_SKETCH_SLOTS
#define HEDGESTREAM_MAX_SKETCH_SLOTS 5
#endif

namespace hedgestream {

inline constexpr std::int32_t kMaxSketchSlots = HEDGESTREAM_MAX_SKETCH_SLOTS;
static_assert(kMaxSketchSlots >= 1 && kMaxSketchSlots <= 16, "sketches hold 1 to 16 slots");

/// Weighted heavy-hitter summary (Misra and Gries, 1982) over block ids.
/// Slots [0, count) are in use, in insertion order. Trivially copyable plain
/// record: one per vertex, 32 bytes for 8-bit block ids.
template <typename BlockId>
struct AffinitySketch {
    static constexpr BlockId kNoBlock = std::numeric_limits<BlockId>::max();
    /// Scores at or below this value count as exhausted.
    static constexpr float kMinScore = 1e-7F;

    std::int8_t count;
    std::int8_t capacity;     // usable slots, at most kMaxSketchSlots
    std::uint16_t evictions;  // updates that hit a full sketch, saturating
    BlockId blocks[kMaxSketchSlots];
    float scores[kMaxSketchSlots];

    void reset(std::int32_t new_capacity) {
        capacity = static_cast<std::int8_t>(new_capacity);
        evictions = 0;
        clear();
    }

    void clear() {
        count = 0;
        clear_slots(0, kMaxSketchSlots);
    }

    /// Slot that tracks `block`, or -1.
    HEDGESTREAM_ALWAYS_INLINE std::int32_t find(BlockId block) const {
#if defined(__SSE2__)
        // One 128-bit comparison covers all slots. The load may extend into
        // the scores of the same record; the mask removes those lanes.
        if constexpr (kFitsVectorLoad) {
            const __m128i ids = _mm_loadu_si128(reinterpret_cast<const __m128i*>(blocks));
            std::uint32_t hits = 0;
            if constexpr (sizeof(BlockId) == 1) {
                hits =
                    _mm_movemask_epi8(_mm_cmpeq_epi8(ids, _mm_set1_epi8(static_cast<char>(block))));
            } else {
                hits = _mm_movemask_epi8(
                    _mm_cmpeq_epi16(ids, _mm_set1_epi16(static_cast<short>(block))));
            }
            constexpr std::int32_t kBytes = sizeof(BlockId);
            hits &= (std::uint32_t{1} << (kBytes * count)) - 1;
            return hits != 0 ? __builtin_ctz(hits) / kBytes : -1;
        }
#endif
        for (std::int32_t slot = 0; slot < count; ++slot)
            if (blocks[slot] == block) return slot;
        return -1;
    }

    float score_of(BlockId block) const {
        const std::int32_t slot = find(block);
        return slot >= 0 ? scores[slot] : 0.0F;
    }

    /// Add `weight` to the affinity to `block`. `decrement_on_reject` makes the
    /// SpaceSaving rule fall back to a Misra-Gries decrement if the new block
    /// is too weak to replace a slot, so that the sketch cannot freeze.
    template <EvictionRule kRule>
    HEDGESTREAM_ALWAYS_INLINE void add(BlockId block, float weight, bool decrement_on_reject) {
        const std::int32_t slot = find(block);
        if (slot >= 0) {
            scores[slot] += weight;
            return;
        }
        if (count < capacity) {
            append(block, weight);
            return;
        }
        if (evictions < std::numeric_limits<std::uint16_t>::max()) ++evictions;

        if constexpr (kRule == EvictionRule::SpaceSaving) {
            const std::int32_t weakest = weakest_slot(capacity);
            if (weight > scores[weakest]) {
                blocks[weakest] = block;
                scores[weakest] = weight;
                return;
            }
            if (!decrement_on_reject) return;
        }
        decrement_all(weight);
    }

    /// Add the credit a vertex collected for the block it is leaving. Unlike
    /// add(), a full sketch gives up its weakest slot if the credit is larger.
    void add_credit(BlockId block, float credit) {
        if (credit <= 0.0F) return;
        const std::int32_t slot = find(block);
        if (slot >= 0) {
            scores[slot] += credit;
            return;
        }
        if (count < capacity) {
            append(block, credit);
            return;
        }
        const std::int32_t weakest = weakest_slot(count);
        if (credit > scores[weakest]) {
            blocks[weakest] = block;
            scores[weakest] = credit;
        }
    }

    /// Multiply all scores by `factor` and drop exhausted slots.
    void decay(float factor) {
        const std::int32_t used = count;
        count = static_cast<std::int8_t>(
            compact(used, [factor](float score) { return score * factor; }));
        clear_slots(count, kMaxSketchSlots);
    }

private:
#if defined(__SSE2__)
    // The load must cover all slots and stay inside the record.
    static constexpr bool kFitsVectorLoad =
        sizeof(BlockId) <= 2 && sizeof(BlockId) * kMaxSketchSlots <= 16 &&
        (sizeof(BlockId) + sizeof(float)) * kMaxSketchSlots >= 16;
#endif

    void append(BlockId block, float score) {
        blocks[count] = block;
        scores[count] = score;
        ++count;
    }

    std::int32_t weakest_slot(std::int32_t slots) const {
        std::int32_t weakest = 0;
        for (std::int32_t slot = 1; slot < slots; ++slot)
            if (scores[slot] < scores[weakest]) weakest = slot;
        return weakest;
    }

    HEDGESTREAM_ALWAYS_INLINE void decrement_all(float weight) {
        const std::int32_t used = capacity;
        count = static_cast<std::int8_t>(
            compact(used, [weight](float score) { return score - weight; }));
        clear_slots(count, used);
    }

    /// Transform the first `used` scores, keep the slots that stay above
    /// kMinScore in order, and return their number.
    template <typename Transform>
    HEDGESTREAM_ALWAYS_INLINE std::int32_t compact(std::int32_t used, Transform transform) {
        std::int32_t kept = 0;
        for (std::int32_t slot = 0; slot < used; ++slot) {
            const float score = transform(scores[slot]);
            if (score > kMinScore) {
                // Usually nothing moves. Storing the block id regardless would
                // stall the vector load of the next find() on this record.
                // (The first test only avoids a false warning for one slot.)
                if (kMaxSketchSlots > 1 && kept != slot) blocks[kept] = blocks[slot];
                scores[kept] = score;
                ++kept;
            }
        }
        return kept;
    }

    void clear_slots(std::int32_t begin, std::int32_t end) {
        for (std::int32_t slot = begin; slot < end; ++slot) {
            blocks[slot] = kNoBlock;
            scores[slot] = 0.0F;
        }
    }
};

}  // namespace hedgestream
