// Bucket priority queue of nets, keyed by their fraction of assigned pins.
#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "hedgestream/compiler.hpp"

namespace hedgestream {

/// Progress of one buffered net during a flush.
struct NetFill {
    static constexpr std::int32_t kDone = -1;

    std::int32_t assigned = 0;  ///< assigned pins, or kDone once the net was processed
    std::uint32_t reciprocal =
        0;  ///< ceil(2^32 / size): turns the division in percent() into a multiply

    NetFill() = default;
    NetFill(std::int32_t num_assigned, std::int32_t size) : assigned(num_assigned) {
        const std::uint64_t one = std::uint64_t{1} << 32;
        const std::uint32_t divisor = size > 0 ? size : 1;
        reciprocal = static_cast<std::uint32_t>((one + divisor - 1) / divisor);
    }

    bool done() const { return assigned < 0; }

    /// floor(100 * assigned / size) for the usual net sizes from 2 to 1024. Larger
    /// nets only get here without the large net rules; rounding may then yield
    /// the next percent, which merely affects the processing order.
    std::int32_t percent() const {
        const std::uint64_t scaled = std::uint32_t(assigned) * 100U;
        return static_cast<std::int32_t>((scaled * reciprocal) >> 32);
    }
};

/// Max-priority queue with one bucket per percent. Within a bucket the most
/// recently pushed net comes first. Entries are never removed when a net moves
/// to a higher bucket; the caller skips nets that are already done.
class FillQueue {
public:
    static constexpr std::int32_t kNumBuckets = 101;

    FillQueue() : buckets_(kNumBuckets) {}

    void clear() {
        for (auto& bucket : buckets_) bucket.clear();
        non_empty_.fill(0);
    }

    HEDGESTREAM_ALWAYS_INLINE void push(std::int32_t net, std::int32_t bucket) {
        buckets_[bucket].push_back(net);
        non_empty_[bucket / 64] |= std::uint64_t{1} << (bucket % 64);
    }

    /// Remove and return the net with the highest key, or -1 if empty.
    std::int32_t pop() {
        for (std::int32_t word = kNumWords - 1; word >= 0; --word) {
            if (non_empty_[word] == 0) continue;
            const std::int32_t bit = 63 - __builtin_clzll(non_empty_[word]);
            auto& bucket = buckets_[word * 64 + bit];
            const std::int32_t net = bucket.back();
            bucket.pop_back();
            if (bucket.empty()) non_empty_[word] &= ~(std::uint64_t{1} << bit);
            return net;
        }
        return -1;
    }

private:
    static constexpr std::int32_t kNumWords = (kNumBuckets + 63) / 64;

    std::vector<std::vector<std::int32_t>> buckets_;
    std::array<std::uint64_t, kNumWords> non_empty_{};
};

}  // namespace hedgestream
