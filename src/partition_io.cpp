#include "hedgestream/partition_io.hpp"

#include <fstream>
#include <functional>
#include <queue>
#include <stdexcept>
#include <utility>

namespace hedgestream {

void assign_isolated_vertices(std::vector<BlockIndex>& partition,
                              const std::vector<std::int64_t>& block_sizes) {
    using Load = std::pair<std::int64_t, BlockIndex>;
    std::priority_queue<Load, std::vector<Load>, std::greater<>> lightest;
    for (std::size_t block = 0; block < block_sizes.size(); ++block)
        lightest.emplace(block_sizes[block], static_cast<BlockIndex>(block));

    for (BlockIndex& block : partition) {
        if (block != kUnassigned) continue;
        const Load load = lightest.top();
        lightest.pop();
        block = load.second;
        lightest.emplace(load.first + 1, load.second);
    }
}

void write_partition(const std::string& path, const std::vector<BlockIndex>& partition) {
    std::ofstream file(path);
    for (const BlockIndex block : partition) file << block << '\n';
    file.close();
    if (!file) throw std::runtime_error("cannot write " + path);
}

}  // namespace hedgestream
