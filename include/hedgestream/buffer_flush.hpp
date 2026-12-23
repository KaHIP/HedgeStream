// Processing order of the buffered nets.
#pragma once

#include <algorithm>
#include <cstdint>
#include <vector>

#include "hedgestream/compiler.hpp"
#include "hedgestream/config.hpp"
#include "hedgestream/fill_queue.hpp"
#include "hedgestream/incidence_index.hpp"
#include "hedgestream/net_buffer.hpp"

namespace hedgestream {

/// Feeds buffered nets to the partitioner, nets with many assigned pins first.
///
/// Nets with more than `large_net_size` pins come last, in arrival order. They
/// cannot be internal to a block and carry no signal for placing new vertices,
/// but would pull far-apart vertices together if processed too early.
class BufferFlusher {
public:
    BufferFlusher(VertexId num_vertices, std::int32_t large_net_size)
        : num_vertices_(num_vertices), large_net_size_(large_net_size) {}

    /// `is_assigned(v)` tells whether v has a block; `process(net)` must assign
    /// all pins of the net. The buffer is left unchanged.
    template <typename IsAssigned, typename Process>
    void flush(const NetBuffer& nets, FlushOrder order, IsAssigned is_assigned, Process process) {
        const std::int64_t num_unassigned = init_fill(nets, is_assigned);
        if (order == FlushOrder::SortedOnce) {
            process_sorted(nets, process);
        } else {
            using Layout = IncidenceIndex::Layout;
            if (IncidenceIndex::preferred_layout(num_unassigned) == Layout::Contiguous)
                process_by_fill<Layout::Contiguous>(nets, num_unassigned, is_assigned, process);
            else process_by_fill<Layout::Linked>(nets, num_unassigned, is_assigned, process);
        }
        for (std::int32_t net = 0; net < nets.size(); ++net)
            if (is_large(nets[net])) process(nets[net]);
    }

private:
    bool is_large(PinSpan pins) const { return pins.size() > large_net_size_; }

    /// Returns the number of unassigned pins of all nets that are not large.
    template <typename IsAssigned>
    std::int64_t init_fill(const NetBuffer& nets, IsAssigned is_assigned) {
        std::int64_t num_unassigned = 0;
        fill_.resize(nets.size());
        for (std::int32_t net = 0; net < nets.size(); ++net) {
            const PinSpan pins = nets[net];
            if (is_large(pins)) continue;
            std::int32_t assigned = 0;
            for (const VertexId v : pins) assigned += is_assigned(v) ? 1 : 0;
            num_unassigned += pins.size() - assigned;
            fill_[net] = NetFill(assigned, pins.size());
        }
        return num_unassigned;
    }

    template <typename Process>
    void process_sorted(const NetBuffer& nets, Process process) {
        std::vector<std::int32_t> order;
        order.reserve(nets.size());
        for (std::int32_t net = 0; net < nets.size(); ++net)
            if (!is_large(nets[net])) order.push_back(net);

        const auto fraction = [&](std::int32_t net) {
            return double(fill_[net].assigned) / double(nets[net].size());
        };
        std::sort(order.begin(), order.end(), [&](std::int32_t a, std::int32_t b) {
            const double fraction_a = fraction(a);
            const double fraction_b = fraction(b);
            return fraction_a != fraction_b ? fraction_a > fraction_b : a > b;
        });
        for (const std::int32_t net : order) process(nets[net]);
    }

    template <IncidenceIndex::Layout kLayout, typename IsAssigned, typename Process>
    void process_by_fill(const NetBuffer& nets, std::int64_t num_unassigned, IsAssigned is_assigned,
                         Process process) {
        index_.build<kLayout>(
            nets, num_vertices_, num_unassigned, [this](PinSpan pins) { return !is_large(pins); },
            [is_assigned](VertexId v) { return !is_assigned(v); });

        queue_.clear();
        for (std::int32_t net = 0; net < nets.size(); ++net)
            if (!is_large(nets[net])) queue_.push(net, fill_[net].percent());

        const auto count_assigned_pin = [this](std::int32_t net) {
            NetFill& fill = fill_[net];
            if (fill.done()) return;
            const std::int32_t old_percent = fill.percent();
            ++fill.assigned;
            const std::int32_t new_percent = fill.percent();
            if (new_percent != old_percent) queue_.push(net, new_percent);
        };
        const auto prefetch_fill = [this](std::int32_t net) { prefetch_for_write(&fill_[net]); };

        for (std::int32_t net = queue_.pop(); net >= 0; net = queue_.pop()) {
            if (fill_[net].done()) continue;
            fill_[net].assigned = NetFill::kDone;
            process(nets[net]);
            // The pins of this net that were unassigned now count for others.
            index_.consume<kLayout>(nets[net], count_assigned_pin, prefetch_fill);
        }
    }

    VertexId num_vertices_;
    std::int32_t large_net_size_;
    std::vector<NetFill> fill_;
    FillQueue queue_;
    IncidenceIndex index_;
};

}  // namespace hedgestream
