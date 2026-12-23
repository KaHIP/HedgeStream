// Partitioning one hypergraph, preloaded or streamed from disk.
#pragma once

#include "options.hpp"

namespace hedgestream::app {

/// Partition the input, print a report per pass, and write the partition.
void run_partition(PartitionOptions options);

}  // namespace hedgestream::app
