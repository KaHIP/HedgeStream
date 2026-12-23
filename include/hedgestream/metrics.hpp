// Quality of a partition.
#pragma once

#include <cstdint>
#include <vector>

#include "hedgestream/hypergraph.hpp"

namespace hedgestream {

struct CutMetrics {
    std::int64_t connectivity = 0;  ///< sum over all nets of (number of blocks touched - 1)
    std::int64_t cut_nets = 0;      ///< nets that touch more than one block
};

/// Accumulates the metrics net by net. Unassigned pins are ignored.
class CutEvaluator {
public:
    explicit CutEvaluator(BlockIndex num_blocks) : last_net_(num_blocks, 0) {}

    /// `block_of(v)` returns the block of v or kUnassigned.
    template <typename BlockOf>
    void add_nets(const Hypergraph& nets, const BlockOf& block_of) {
        for (const PinSpan net : nets) {
            ++net_;
            std::int64_t blocks_touched = 0;
            for (const VertexId v : net) {
                const BlockIndex block = block_of(v);
                if (block == kUnassigned || last_net_[block] == net_) continue;
                last_net_[block] = net_;
                ++blocks_touched;
            }
            if (blocks_touched > 1) {
                metrics_.connectivity += blocks_touched - 1;
                ++metrics_.cut_nets;
            }
        }
    }

    const CutMetrics& metrics() const { return metrics_; }

private:
    std::vector<std::int64_t> last_net_;  // per block: last net that touched it
    std::int64_t net_ = 0;
    CutMetrics metrics_;
};

template <typename BlockOf>
CutMetrics evaluate_cut(const Hypergraph& hypergraph, BlockIndex num_blocks,
                        const BlockOf& block_of) {
    CutEvaluator evaluator(num_blocks);
    evaluator.add_nets(hypergraph, block_of);
    return evaluator.metrics();
}

}  // namespace hedgestream
