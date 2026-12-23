// Tests of the building blocks of the partitioner.

#include <algorithm>
#include <cstdint>
#include <random>
#include <vector>

#include "check.hpp"
#include "hedgestream/affinity_sketch.hpp"
#include "hedgestream/block_loads.hpp"
#include "hedgestream/buffer_flush.hpp"
#include "hedgestream/dispatch.hpp"
#include "hedgestream/fill_queue.hpp"

using namespace hedgestream;

namespace {

void block_loads_track_the_minimum() {
    constexpr BlockIndex kBlocks = 37;
    constexpr std::int64_t kMaxSize = 20;
    BlockLoads loads(kBlocks, kMaxSize);
    std::vector<std::int64_t> expected(kBlocks, 0);
    std::mt19937 rng(1);
    for (int step = 0; step < 5000; ++step) {
        const auto block = static_cast<BlockIndex>(rng() % kBlocks);
        if (rng() % 2 == 0 && expected[block] < kMaxSize) {
            loads.increment(block);
            ++expected[block];
        } else if (expected[block] > 0) {
            loads.decrement(block);
            --expected[block];
        }
        CHECK(loads.sizes() == expected);
        CHECK(loads.min_size() == *std::min_element(expected.begin(), expected.end()));
        CHECK(loads.size(loads.least_loaded()) == loads.min_size());
    }
}

template <typename BlockId>
AffinitySketch<BlockId> make_sketch(std::int32_t capacity) {
    AffinitySketch<BlockId> sketch;
    sketch.reset(capacity);
    return sketch;
}

template <typename BlockId>
void sketch_finds_exactly_its_blocks() {
    for (std::int32_t capacity = 1; capacity <= kMaxSketchSlots; ++capacity) {
        auto sketch = make_sketch<BlockId>(capacity);
        for (std::int32_t i = 0; i < capacity; ++i) {
            CHECK(sketch.find(BlockId(10 + i)) == -1);
            sketch.template add<EvictionRule::MisraGries>(BlockId(10 + i), float(i + 1), false);
            for (std::int32_t j = 0; j <= i; ++j) CHECK(sketch.find(BlockId(10 + j)) == j);
        }
        // The marker of unused slots is never found.
        CHECK(sketch.find(AffinitySketch<BlockId>::kNoBlock) == -1);
        CHECK(sketch.score_of(BlockId(10)) == 1.0F);
        CHECK(sketch.score_of(BlockId(99)) == 0.0F);
    }
}

void full_sketch_applies_the_eviction_rule() {
    if (kMaxSketchSlots < 2) return;
    auto full = make_sketch<std::uint8_t>(2);
    full.add<EvictionRule::MisraGries>(1, 1.0F, false);
    full.add<EvictionRule::MisraGries>(2, 3.0F, false);

    auto misra_gries = full;
    misra_gries.add<EvictionRule::MisraGries>(3, 1.0F, false);
    CHECK(misra_gries.count == 1 && misra_gries.blocks[0] == 2 && misra_gries.scores[0] == 2.0F);
    CHECK(misra_gries.evictions == 1);

    auto replaced = full;
    replaced.add<EvictionRule::SpaceSaving>(3, 2.0F, false);
    CHECK(replaced.count == 2 && replaced.blocks[0] == 3 && replaced.scores[0] == 2.0F);

    auto rejected = full;
    rejected.add<EvictionRule::SpaceSaving>(3, 0.5F, false);
    CHECK(rejected.scores[0] == 1.0F && rejected.scores[1] == 3.0F);

    auto decremented = full;
    decremented.add<EvictionRule::SpaceSaving>(3, 0.5F, true);
    CHECK(decremented.scores[0] == 0.5F && decremented.scores[1] == 2.5F);
}

void credit_replaces_only_weaker_slots() {
    if (kMaxSketchSlots < 2) return;
    auto sketch = make_sketch<std::uint16_t>(2);
    sketch.add_credit(1, 1.0F);
    sketch.add_credit(2, 3.0F);
    sketch.add_credit(3, 0.5F);
    CHECK(sketch.find(3) == -1);
    sketch.add_credit(3, 2.0F);
    CHECK(sketch.score_of(3) == 2.0F && sketch.find(1) == -1 && sketch.score_of(2) == 3.0F);
    sketch.add_credit(4, 0.0F);
    CHECK(sketch.find(4) == -1);
}

void decay_drops_exhausted_slots() {
    if (kMaxSketchSlots < 2) return;
    auto sketch = make_sketch<std::uint8_t>(2);
    sketch.add_credit(1, 1e-7F);
    sketch.add_credit(2, 4.0F);
    sketch.decay(0.5F);
    CHECK(sketch.count == 1 && sketch.blocks[0] == 2 && sketch.scores[0] == 2.0F);
}

void net_fill_rounds_down() {
    for (std::int32_t size = 1; size <= 1024; ++size)
        for (std::int32_t assigned = 0; assigned <= size; ++assigned)
            if (size > 1) CHECK(NetFill(assigned, size).percent() == 100 * assigned / size);
}

void fill_queue_pops_by_bucket_then_recency() {
    FillQueue queue;
    CHECK(queue.pop() == -1);
    queue.push(1, 5);
    queue.push(2, 100);
    queue.push(3, 5);
    queue.push(4, 63);
    queue.push(5, 64);
    for (const std::int32_t expected : {2, 5, 4, 3, 1, -1}) CHECK(queue.pop() == expected);
}

/// Order in which a flush processes the nets, starting from `assigned`.
std::vector<std::int32_t> flush_order(const std::vector<std::vector<VertexId>>& nets,
                                      std::vector<bool> assigned, FlushOrder order,
                                      std::int32_t large_net_size) {
    NetBuffer buffer;
    for (const auto& net : nets) buffer.append({net.data(), std::int32_t(net.size())});
    BufferFlusher flusher(VertexId(assigned.size()), large_net_size);
    std::vector<std::int32_t> processed;
    flusher.flush(
        buffer, order, [&](VertexId v) { return bool(assigned[v]); },
        [&](PinSpan net) {
            for (std::int32_t i = 0; i < buffer.size(); ++i)
                if (buffer[i].begin() == net.begin()) processed.push_back(i);
            for (const VertexId v : net) assigned[v] = true;
        });
    return processed;
}

void flush_prefers_nets_with_assigned_pins() {
    const std::vector<std::vector<VertexId>> nets = {
        {6, 7}, {0, 1, 2, 3, 4, 5, 6, 7}, {1, 2}, {0, 1}, {3, 4}};
    const std::vector<bool> assigned = {true, false, false, false, false, false, false, false};
    using Order = std::vector<std::int32_t>;
    // Net 3 is half assigned, which completes half of net 2. The others are
    // tied at zero: most recent first. Net 1 is large and thus last.
    CHECK((flush_order(nets, assigned, FlushOrder::Incremental, 4) == Order{3, 2, 4, 0, 1}));
    // Ranked once: net 2 does not benefit from net 3.
    CHECK((flush_order(nets, assigned, FlushOrder::SortedOnce, 4) == Order{3, 4, 2, 0, 1}));
}

void both_index_layouts_visit_in_the_same_order() {
    using Layout = IncidenceIndex::Layout;
    std::mt19937 rng(7);
    constexpr VertexId kVertices = 50;
    NetBuffer buffer;
    std::int64_t entries = 0;
    for (int net = 0; net < 80; ++net) {
        std::vector<VertexId> pins;
        for (int i = 0; i < 6; ++i) pins.push_back(VertexId(rng() % kVertices));
        buffer.append({pins.data(), std::int32_t(pins.size())});
        entries += std::count_if(pins.begin(), pins.end(), [](VertexId v) { return v % 3 != 0; });
    }
    const auto visits = [&](auto layout) {
        constexpr Layout kLayout = decltype(layout)::value;
        IncidenceIndex index;
        std::vector<std::int32_t> visited;
        for (int repetition = 0; repetition < 2; ++repetition) {
            index.build<kLayout>(
                buffer, kVertices, entries, [](PinSpan) { return true; },
                [](VertexId v) { return v % 3 != 0; });
            for (std::int32_t net = 0; net < buffer.size(); ++net)
                index.consume<kLayout>(
                    buffer[net], [&](std::int32_t other) { visited.push_back(other); },
                    [](std::int32_t) {});
        }
        return visited;
    };
    const auto linked = visits(std::integral_constant<Layout, Layout::Linked>{});
    const auto contiguous = visits(std::integral_constant<Layout, Layout::Contiguous>{});
    CHECK(std::int64_t(linked.size()) == 2 * entries);
    CHECK(linked == contiguous);
}

void block_id_type_leaves_room_for_the_marker() {
    const auto bytes = [](BlockIndex num_blocks) {
        return with_block_id_type(num_blocks,
                                  [](auto tag) { return sizeof(typename decltype(tag)::type); });
    };
    CHECK(bytes(2) == 1 && bytes(255) == 1);
    CHECK(bytes(256) == 2 && bytes(65535) == 2);
    CHECK(bytes(65536) == 4);
}

}  // namespace

int main() {
    block_loads_track_the_minimum();
    sketch_finds_exactly_its_blocks<std::uint8_t>();
    sketch_finds_exactly_its_blocks<std::uint16_t>();
    sketch_finds_exactly_its_blocks<std::int32_t>();
    full_sketch_applies_the_eviction_rule();
    credit_replaces_only_weaker_slots();
    decay_drops_exhausted_slots();
    net_fill_rounds_down();
    fill_queue_pops_by_bucket_then_recency();
    flush_prefers_nets_with_assigned_pins();
    both_index_layouts_visit_in_the_same_order();
    block_id_type_leaves_room_for_the_marker();
    return check::summary();
}
