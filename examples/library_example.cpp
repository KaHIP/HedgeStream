// Partition a hypergraph with the library and print the quality.
//
// usage: library_example <file.hgr>
#include <cstdint>
#include <exception>
#include <iostream>

#include "hedgestream/hmetis_reader.hpp"
#include "hedgestream/metrics.hpp"
#include "hedgestream/partitioner.hpp"

int main(int argc, char** argv) try {
    if (argc != 2) {
        std::cerr << "usage: " << argv[0] << " <file.hgr>\n";
        return 1;
    }
    const hedgestream::Hypergraph hypergraph = hedgestream::read_hmetis(argv[1]);

    hedgestream::Config config;  // the defaults are the recommended configuration
    config.num_vertices = hypergraph.num_vertices();
    config.num_nets = hypergraph.num_nets();  // an estimate is sufficient
    config.num_blocks = 8;
    config.epsilon = 0.03;

    // 8-bit block ids suffice for up to 255 blocks, see dispatch.hpp.
    hedgestream::Partitioner<std::uint8_t> partitioner(config);
    for (int pass = 0; pass < 3; ++pass) {
        partitioner.begin_pass();
        for (const hedgestream::PinSpan net : hypergraph) partitioner.add_net(net);
        partitioner.end_pass();
    }

    const auto block_of = [&](hedgestream::VertexId v) { return partitioner.block_of(v); };
    const auto metrics = hedgestream::evaluate_cut(hypergraph, config.num_blocks, block_of);
    std::cout << "connectivity: " << metrics.connectivity << "\n"
              << "cut nets:     " << metrics.cut_nets << "\n"
              << "imbalance:    " << 100.0 * partitioner.imbalance() << " %\n"
              << "vertex 0 is in block " << partitioner.block_of(0) << "\n";
} catch (const std::exception& error) {
    std::cerr << "Error: " << error.what() << "\n";
    return 1;
}
