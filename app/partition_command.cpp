#include "partition_command.hpp"

#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#include "hedgestream/dispatch.hpp"
#include "hedgestream/hmetis_reader.hpp"
#include "hedgestream/metrics.hpp"
#include "hedgestream/partition_io.hpp"
#include "hedgestream/partitioner.hpp"
#include "net_source.hpp"
#include "timer.hpp"

namespace hedgestream::app {
namespace {

void print_table_header() {
    std::cout << std::setw(6) << std::right << "Pass" << std::setw(12) << "Conn" << std::setw(12)
              << "CutNets" << std::setw(10) << "Imbal%" << std::setw(12) << "Time(ms)"
              << std::setw(12) << "ns/pin" << std::setw(12) << "Mem(KB)" << "\n"
              << std::string(76, '-') << "\n";
}

void print_pass(std::int32_t pass, const CutMetrics& metrics, double imbalance, double kernel_ms,
                std::int64_t num_pins, std::size_t memory_bytes) {
    const double ns_per_pin = num_pins > 0 ? kernel_ms * 1e6 / double(num_pins) : 0.0;
    std::cout << std::setw(6) << std::right << pass + 1 << std::setw(12) << metrics.connectivity
              << std::setw(12) << metrics.cut_nets << std::setw(9) << std::fixed
              << std::setprecision(2) << imbalance * 100 << "%" << std::setw(11)
              << std::setprecision(1) << kernel_ms << "ms" << std::setw(10) << ns_per_pin << "ns"
              << std::setw(10) << memory_bytes / 1024 << "KB\n";
}

[[maybe_unused]] void print_work_counters(const WorkCounters& work, BlockIndex num_blocks) {
    std::cout << "PROF classify=" << work.classified_pins
              << " assign_scan=" << work.placement_candidates << " ll_calls=" << work.placements
              << " ll_cost=" << work.placements * std::uint64_t(num_blocks)
              << " aff_iters=" << work.vote_candidates << " mg_updates=" << work.sketch_updates
              << " move_mg=" << work.move_sketch_candidates
              << " move_occ=" << work.move_net_candidates << "\n";
}

void print_statistics(const Statistics& statistics) {
    const double internal_share =
        statistics.processed_nets > 0
            ? double(statistics.internal_nets) / double(statistics.processed_nets)
            : 0.0;
    std::cout << "COUNTERS moves_pass=" << statistics.moves_in_passes
              << " moves_sweep=" << statistics.moves_in_sweeps
              << " sweep_rounds=" << statistics.sweep_rounds << " shortcut_share=" << std::fixed
              << std::setprecision(6) << internal_share << "\n";
}

void print_block_sizes(const std::vector<std::int64_t>& sizes) {
    std::cout << "\nBlock sizes:";
    for (std::size_t block = 0; block < sizes.size(); ++block) {
        if (block % 16 == 0) std::cout << "\n  ";
        std::cout << std::setw(8) << sizes[block];
    }
    std::cout << "\n";
}

template <typename PartitionerT, typename Source>
CutMetrics evaluate(const PartitionerT& partitioner, Source& source) {
    CutEvaluator evaluator(partitioner.num_blocks());
    source.rewind();
    while (const Hypergraph* nets = source.next())
        evaluator.add_nets(*nets, [&](VertexId v) { return partitioner.block_of(v); });
    return evaluator.metrics();
}

/// `setup_ms` is file access before the first pass, charged to its wall time.
template <typename PartitionerT, typename Source>
void partition(const PartitionOptions& options, Source& source, double setup_ms) {
    PartitionerT partitioner(options.config);
    print_table_header();

    for (std::int32_t pass = 0; pass < options.passes; ++pass) {
        partitioner.begin_pass();
        source.rewind();

        // The kernel time excludes reading and parsing for both sources.
        const Timer wall_timer;
        double kernel_ms = 0.0;
        std::int64_t num_pins = 0;
        while (const Hypergraph* nets = source.next()) {
            const Timer kernel_timer;
            for (const PinSpan net : *nets) partitioner.add_net(net);
            kernel_ms += kernel_timer.elapsed_ms();
            num_pins += nets->num_pins();
        }
        const Timer end_timer;
        partitioner.end_pass();
        kernel_ms += end_timer.elapsed_ms();
        const double wall_ms = wall_timer.elapsed_ms() + (pass == 0 ? setup_ms : 0.0);

        if constexpr (kProfile)
            print_work_counters(partitioner.work_counters(), partitioner.num_blocks());

        // Evaluating the partition is expensive and thus left to the last pass.
        const bool last = pass == options.passes - 1;
        print_pass(pass, last ? evaluate(partitioner, source) : CutMetrics{},
                   last ? partitioner.imbalance() : 0.0, kernel_ms, num_pins,
                   partitioner.memory_bytes());
        if constexpr (Source::kStreamsFile)
            std::cout << "STREAMWALL pass=" << pass + 1 << " wall_s=" << std::fixed
                      << std::setprecision(3) << wall_ms / 1000.0 << "\n";
    }

    print_statistics(partitioner.statistics());
    if constexpr (!Source::kStreamsFile) print_block_sizes(partitioner.block_sizes());

    if (!options.output.empty()) {
        std::vector<BlockIndex> blocks = extract_partition(partitioner);
        assign_isolated_vertices(blocks, partitioner.block_sizes());
        write_partition(options.output, blocks);
    }
}

template <typename Source>
void dispatch(const PartitionOptions& options, Source& source, double setup_ms = 0.0) {
    with_block_id_type(options.config.num_blocks, [&](auto block_id) {
        with_objective_policy(options.objective, [&](auto policy) {
            using PartitionerT =
                Partitioner<typename decltype(block_id)::type, typename decltype(policy)::type>;
            partition<PartitionerT>(options, source, setup_ms);
        });
    });
}

void print_parameters(const PartitionOptions& options) {
    std::cout << "k=" << options.config.num_blocks << ", passes=" << options.passes
              << ", eps=" << options.config.epsilon << ", t=" << options.config.sketch_slots
              << "\n\n";
}

/// To be called after the last net has been read.
void warn_if_nets_are_missing(const HmetisReader& reader) {
    if (reader.num_missing_nets() > 0)
        std::cerr << "Warning: the header announces " << reader.num_missing_nets()
                  << " more nets than the file contains\n";
}

void partition_streamed(PartitionOptions& options, HmetisReader& reader) {
    const HmetisHeader& header = reader.header();
    std::cout << "File:     " << options.input << " (streaming)\n"
              << "Vertices: " << header.num_vertices << "\n"
              << "Edges:    " << header.num_nets << "\n";
    print_parameters(options);

    // The size penalty depends on the number of nets with at least two pins.
    // Counting them up front makes both sources compute the same partition.
    const Timer timer;
    options.config.num_nets = reader.count_nets();
    const double setup_ms = timer.elapsed_ms();

    FileSource source(reader);
    dispatch(options, source, setup_ms);
    warn_if_nets_are_missing(reader);
}

void partition_preloaded(PartitionOptions& options, HmetisReader& reader) {
    const HmetisHeader& header = reader.header();
    std::cout << "File:     " << options.input << "\n"
              << "Vertices: " << header.num_vertices << "\n"
              << "Edges:    " << header.num_nets << "\n"
              << "Format:   " << header.format
              << (header.has_net_weights() ? " (edge weights)" : "")
              << (header.has_vertex_weights() ? " (vertex weights)" : "") << "\n";
    print_parameters(options);

    const Hypergraph hypergraph = reader.read_all();
    warn_if_nets_are_missing(reader);
    std::cout << "Read " << hypergraph.num_nets() << " hyperedges, " << hypergraph.num_pins()
              << " total pins\n\n";
    options.config.num_nets = hypergraph.num_nets();

    MemorySource source(hypergraph);
    dispatch(options, source);
}

/// Tell the user if the build reserves fewer sketch slots than requested.
void warn_if_slots_are_clamped(std::int32_t requested_slots) {
    if (requested_slots <= kMaxSketchSlots) return;
    std::cerr << "Warning: using " << kMaxSketchSlots << " instead of " << requested_slots
              << " sketch slots; build with -DHEDGESTREAM_MAX_SKETCH_SLOTS=" << requested_slots
              << " to use more\n";
}

/// Fail before the computation rather than after it.
void require_writable(const std::string& path) {
    namespace fs = std::filesystem;
    const auto fail = [&path] { throw std::runtime_error("cannot write " + path); };
    if (fs::is_directory(path)) fail();
    // Opening and closing a pipe would signal the end of the output to its
    // reader, and removing the new file would destroy a dangling link.
    const bool exists = fs::exists(path);
    if (exists ? !fs::is_regular_file(path) : fs::is_symlink(path)) return;
    if (!std::ofstream(path, std::ios::app)) fail();
    if (!exists) fs::remove(path);
}

}  // namespace

void run_partition(PartitionOptions options) {
    HmetisReader reader(options.input);
    options.config.num_vertices = reader.header().num_vertices;
    validate(options.config);
    warn_if_slots_are_clamped(options.config.sketch_slots);
    if (!options.output.empty()) require_writable(options.output);
    if (options.stream) partition_streamed(options, reader);
    else partition_preloaded(options, reader);
}

}  // namespace hedgestream::app
