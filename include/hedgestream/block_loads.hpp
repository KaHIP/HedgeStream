// Block sizes with constant-time access to the least loaded block.
#pragma once

#include <algorithm>
#include <cstdint>
#include <numeric>
#include <utility>
#include <vector>

#include "hedgestream/compiler.hpp"
#include "hedgestream/types.hpp"

namespace hedgestream {

/// Keeps all blocks sorted by size. Sizes only change by one, so an update
/// swaps the block with the first or last block of its size class: O(1).
class BlockLoads {
public:
    /// All blocks start empty; no block may grow beyond `max_size` + 2.
    BlockLoads(BlockIndex num_blocks, std::int64_t max_size)
        : size_(num_blocks, 0), order_(num_blocks), position_(num_blocks) {
        std::iota(order_.begin(), order_.end(), 0);
        // All keys are equal, but std::sort is not stable: for more than 16
        // blocks it permutes them. This initial permutation decides ties
        // between equally loaded blocks, so removing the call would change
        // the computed partitions.
        std::sort(order_.begin(), order_.end(),
                  [this](BlockIndex a, BlockIndex b) { return size_[a] < size_[b]; });
        for (BlockIndex p = 0; p < num_blocks; ++p) position_[order_[p]] = p;
        first_with_size_.assign(max_size + 4, num_blocks);
        first_with_size_[0] = 0;
    }

    std::int64_t size(BlockIndex block) const { return size_[block]; }
    const std::vector<std::int64_t>& sizes() const { return size_; }

    BlockIndex least_loaded() const { return order_[0]; }
    std::int64_t min_size() const { return size_[order_[0]]; }

    HEDGESTREAM_ALWAYS_INLINE void increment(BlockIndex block) {
        const std::int64_t size = size_[block];
        const BlockIndex last_of_class = first_with_size_[size + 1] - 1;
        swap_to(block, last_of_class);
        first_with_size_[size + 1] = last_of_class;
        size_[block] = size + 1;
    }

    HEDGESTREAM_ALWAYS_INLINE void decrement(BlockIndex block) {
        const std::int64_t size = size_[block];
        const BlockIndex first_of_class = first_with_size_[size];
        swap_to(block, first_of_class);
        first_with_size_[size] = first_of_class + 1;
        size_[block] = size - 1;
    }

private:
    HEDGESTREAM_ALWAYS_INLINE void swap_to(BlockIndex block, BlockIndex target) {
        const BlockIndex source = position_[block];
        const BlockIndex other = order_[target];
        order_[target] = block;
        order_[source] = other;
        position_[block] = target;
        position_[other] = source;
    }

    std::vector<std::int64_t> size_;
    std::vector<BlockIndex> order_;            // blocks by ascending size
    std::vector<BlockIndex> position_;         // inverse of order_
    std::vector<BlockIndex> first_with_size_;  // [s]: first position in order_ with size >= s
};

}  // namespace hedgestream
