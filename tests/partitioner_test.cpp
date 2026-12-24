// Tests of the partitioner through its public interface.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <random>
#include <stdexcept>
#include <vector>

#include "check.hpp"
#include "hedgestream/hypergraph.hpp"
#include "hedgestream/metrics.hpp"
#include "hedgestream/partitioner.hpp"

using namespace hedgestream;

namespace {

/// Clusters of equal size; every tenth net connects two of them.
Hypergraph clustered(VertexId num_clusters, VertexId cluster_size, int num_nets) {
    std::mt19937 rng(3);
    Hypergraph hypergraph(num_clusters * cluster_size);
    for (int net = 0; net < num_nets; ++net) {
        VertexId cluster = VertexId(rng() % num_clusters);
        for (int i = 0; i < 4; ++i) {
            if (i == 2 && net % 10 == 0) cluster = VertexId(rng() % num_clusters);
            hypergraph.add_pin(cluster * cluster_size + VertexId(rng() % cluster_size));
        }
        hypergraph.finish_net();
    }
    return hypergraph;
}

Config config_for(const Hypergraph& hypergraph, BlockIndex num_blocks) {
    Config config;
    config.num_vertices = hypergraph.num_vertices();
    config.num_blocks = num_blocks;
    config.num_nets = hypergraph.num_nets();
    return config;
}

template <typename PartitionerT>
void run_pass(PartitionerT& partitioner, const Hypergraph& hypergraph) {
    partitioner.begin_pass();
    for (const PinSpan net : hypergraph) partitioner.add_net(net);
    partitioner.end_pass();
}

template <typename PartitionerT>
void check_partition(const PartitionerT& partitioner, double epsilon) {
    const BlockIndex num_blocks = partitioner.num_blocks();
    std::vector<std::int64_t> sizes(num_blocks, 0);
    for (VertexId v = 0; v < partitioner.num_vertices(); ++v) {
        CHECK(partitioner.block_of(v) >= 0 && partitioner.block_of(v) < num_blocks);
        ++sizes[partitioner.block_of(v)];
    }
    CHECK(sizes == partitioner.block_sizes());
    const double ideal = std::ceil(double(partitioner.num_vertices()) / num_blocks);
    CHECK(double(*std::max_element(sizes.begin(), sizes.end())) <=
          std::floor((1.0 + epsilon) * ideal));
}

void partitions_are_complete_and_balanced() {
    const Hypergraph hypergraph = clustered(16, 100, 20000);
    for (const double epsilon : {0.0, 0.03}) {
        for (const BlockIndex num_blocks : {2, 16, 200}) {
            Config config = config_for(hypergraph, num_blocks);
            config.epsilon = epsilon;
            Partitioner<std::uint8_t> partitioner(config);
            for (int pass = 0; pass < 3; ++pass) {
                run_pass(partitioner, hypergraph);
                check_partition(partitioner, epsilon);
            }
        }
    }
}

/// Every slot adaptation with one compile-time policy.
template <typename BlockId, Objective kObjective, EvictionRule kEviction, bool kSamplePins>
void check_policy(const Hypergraph& hypergraph) {
    for (int adaptation = 0; adaptation <= int(SlotAdaptation::FullForLowDegree); ++adaptation) {
        Config config = config_for(hypergraph, 16);
        config.slot_adaptation = static_cast<SlotAdaptation>(adaptation);
        config.pin_sampling_threshold = 2;
        Partitioner<BlockId, Policy<kObjective, kEviction, kSamplePins>> partitioner(config);
        for (int pass = 0; pass < 2; ++pass) run_pass(partitioner, hypergraph);
        check_partition(partitioner, config.epsilon);
    }
}

template <typename BlockId, Objective kObjective>
void check_objective(const Hypergraph& hypergraph) {
    check_policy<BlockId, kObjective, EvictionRule::MisraGries, false>(hypergraph);
    check_policy<BlockId, kObjective, EvictionRule::MisraGries, true>(hypergraph);
    check_policy<BlockId, kObjective, EvictionRule::SpaceSaving, false>(hypergraph);
    check_policy<BlockId, kObjective, EvictionRule::SpaceSaving, true>(hypergraph);
}

void all_policies_compute_valid_partitions() {
    const Hypergraph hypergraph = clustered(16, 50, 5000);
    check_objective<std::uint8_t, Objective::Connectivity>(hypergraph);
    check_objective<std::uint16_t, Objective::CutSquared>(hypergraph);
    check_objective<std::int32_t, Objective::CutBinary>(hypergraph);
    check_objective<std::uint8_t, Objective::CutBlend>(hypergraph);
}

/// The block id type only affects memory, not the result.
void block_id_types_agree() {
    const Hypergraph hypergraph = clustered(16, 100, 20000);
    const Config config = config_for(hypergraph, 64);
    Partitioner<std::uint8_t> narrow(config);
    Partitioner<std::uint16_t> medium(config);
    Partitioner<std::int32_t> wide(config);
    for (int pass = 0; pass < 2; ++pass) {
        run_pass(narrow, hypergraph);
        run_pass(medium, hypergraph);
        run_pass(wide, hypergraph);
    }
    for (VertexId v = 0; v < hypergraph.num_vertices(); ++v) {
        CHECK(narrow.block_of(v) == medium.block_of(v));
        CHECK(narrow.block_of(v) == wide.block_of(v));
    }
}

/// Nets of 2 to 200 pins without structure: they touch many blocks, often with
/// equally many pins.
Hypergraph unstructured(VertexId num_vertices, int num_nets) {
    std::mt19937 rng(7);
    Hypergraph hypergraph(num_vertices);
    for (int net = 0; net < num_nets; ++net) {
        const auto size = VertexId(net % 100 == 0 ? 200 : 2 + rng() % 20);
        const auto first = VertexId(rng() % num_vertices);
        const auto stride = VertexId(1 + rng() % 40);
        for (VertexId i = 0; i < size; ++i) hypergraph.add_pin((first + i * stride) % num_vertices);
        hypergraph.finish_net();
    }
    return hypergraph;
}

template <typename PolicyT>
void add_to_checksum(std::uint32_t& checksum, const Hypergraph& hypergraph, BlockIndex num_blocks) {
    Partitioner<std::uint16_t, PolicyT> partitioner(config_for(hypergraph, num_blocks));
    for (int pass = 0; pass < 3; ++pass) run_pass(partitioner, hypergraph);
    for (VertexId v = 0; v < hypergraph.num_vertices(); ++v)
        checksum = (checksum ^ std::uint32_t(partitioner.block_of(v))) * 16777619U;  // FNV-1a
}

/// The partitions must not depend on the compiler, the CPU or the standard
/// library. A change that intentionally alters partitions updates the checksum.
void partitions_are_the_same_on_every_platform() {
    if constexpr (kMaxSketchSlots >= Config{}.sketch_slots) {
        constexpr std::uint32_t kExpected = 993263674U;
        std::uint32_t checksum = 2166136261U;
        for (const Hypergraph& hypergraph : {clustered(40, 100, 20000), unstructured(9973, 20000)})
            for (const BlockIndex num_blocks : {2, 17, 64, 700}) {
                add_to_checksum<Policy<Objective::Connectivity>>(checksum, hypergraph, num_blocks);
                add_to_checksum<Policy<Objective::CutSquared>>(checksum, hypergraph, num_blocks);
            }
        if (checksum != kExpected) std::cerr << "checksum: " << checksum << "U\n";
        CHECK(checksum == kExpected);
    }
}

void clusters_are_found() {
    if (kMaxSketchSlots < 2) return;  // moves need two tracked blocks
    const Hypergraph hypergraph = clustered(8, 200, 20000);
    Partitioner<std::uint8_t> partitioner(config_for(hypergraph, 8));
    for (int pass = 0; pass < 3; ++pass) run_pass(partitioner, hypergraph);
    const CutMetrics metrics =
        evaluate_cut(hypergraph, 8, [&](VertexId v) { return partitioner.block_of(v); });
    // Every tenth net spans two random clusters, a random partition cuts almost all.
    CHECK(metrics.cut_nets < hypergraph.num_nets() / 4);
}

void vertices_without_nets_stay_unassigned() {
    Hypergraph hypergraph(4);
    const VertexId net[] = {0, 2};
    hypergraph.add_net({net, 2});
    Partitioner<std::uint8_t> partitioner(config_for(hypergraph, 2));
    run_pass(partitioner, hypergraph);
    CHECK(partitioner.block_of(0) != kUnassigned && partitioner.block_of(2) != kUnassigned);
    CHECK(partitioner.block_of(1) == kUnassigned && partitioner.block_of(3) == kUnassigned);
}

void internal_nets_are_skipped_when_restreaming() {
    Hypergraph hypergraph(4);
    const VertexId net[] = {0, 1};
    hypergraph.add_net({net, 2});
    Partitioner<std::uint8_t> partitioner(config_for(hypergraph, 2));
    partitioner.begin_pass();
    CHECK(partitioner.add_net(hypergraph.net(0)));
    partitioner.end_pass();
    CHECK(partitioner.block_of(0) == partitioner.block_of(1));
    partitioner.begin_pass();
    CHECK(!partitioner.add_net(hypergraph.net(0)));
}

void invalid_configurations_are_rejected() {
    Config valid;
    valid.num_vertices = 1000;
    valid.num_blocks = 255;
    Partitioner<std::uint8_t> accepted(valid);
    CHECK(accepted.num_blocks() == 255);

    const auto rejects = [&valid](auto change) {
        Config config = valid;
        change(config);
        CHECK_THROWS(Partitioner<std::uint8_t>(config), std::invalid_argument);
    };
    rejects([](Config& c) { c.num_blocks = 256; });  // needs a wider block id
    rejects([](Config& c) { c.num_blocks = 0; });
    rejects([](Config& c) { c.num_vertices = 0; });
    rejects([](Config& c) { c.gamma = 60.0; });
    rejects([](Config& c) { c.epsilon = -0.1; });
    rejects([](Config& c) { c.sketch_slots = -1; });
    rejects([](Config& c) { c.buffer_capacity = -1; });
    rejects([](Config& c) { c.candidate_cap = -1; });
}

}  // namespace

int main() {
    partitions_are_complete_and_balanced();
    all_policies_compute_valid_partitions();
    block_id_types_agree();
    partitions_are_the_same_on_every_platform();
    clusters_are_found();
    vertices_without_nets_stay_unassigned();
    internal_nets_are_skipped_when_restreaming();
    invalid_configurations_are_rejected();
    return check::summary();
}
