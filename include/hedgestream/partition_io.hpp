// Completing and writing partitions.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "hedgestream/types.hpp"

namespace hedgestream {

/// Assign every unassigned vertex (those without nets) to the block that is
/// lightest at that time, the one with the smallest index in case of ties.
void assign_isolated_vertices(std::vector<BlockIndex>& partition,
                              const std::vector<std::int64_t>& block_sizes);

/// Write one block id per line. Throws std::runtime_error on failure.
void write_partition(const std::string& path, const std::vector<BlockIndex>& partition);

/// Copy the current assignment out of a partitioner.
template <typename PartitionerT>
std::vector<BlockIndex> extract_partition(const PartitionerT& partitioner) {
    std::vector<BlockIndex> partition(partitioner.num_vertices());
    for (VertexId v = 0; v < partitioner.num_vertices(); ++v)
        partition[v] = partitioner.block_of(v);
    return partition;
}

}  // namespace hedgestream
