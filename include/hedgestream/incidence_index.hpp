// Index from unassigned vertices to the buffered nets that contain them.
#pragma once

#include <cstdint>
#include <vector>

#include "hedgestream/compiler.hpp"
#include "hedgestream/net_buffer.hpp"
#include "hedgestream/types.hpp"

namespace hedgestream {

/// Two layouts with identical visiting order (descending net index):
/// linked lists are cheap to build and win for small indexes, contiguous
/// ranges (CSR) can be prefetched and win once the index outgrows the caches.
class IncidenceIndex {
public:
    enum class Layout { Linked, Contiguous };

    static Layout preferred_layout(std::int64_t num_entries) {
        return num_entries > kContiguousThreshold ? Layout::Contiguous : Layout::Linked;
    }

    /// Index the pins of all buffered nets accepted by `include_net` that are
    /// accepted by `include_vertex`; there are exactly `num_entries` of them.
    /// All entries of the previous build must have been consumed.
    template <Layout kLayout, typename IncludeNet, typename IncludeVertex>
    void build(const NetBuffer& nets, VertexId num_vertices, std::int64_t num_entries,
               IncludeNet include_net, IncludeVertex include_vertex) {
        const auto for_each_entry = [&](auto&& visit) {
            for (std::int32_t net = 0; net < nets.size(); ++net) {
                const PinSpan pins = nets[net];
                if (!include_net(pins)) continue;
                for (const VertexId v : pins)
                    if (include_vertex(v)) visit(v, net);
            }
        };

        if (head_.empty()) head_.assign(num_vertices, kNone);
        nets_.resize(num_entries);
        if constexpr (kLayout == Layout::Contiguous) {
            build_contiguous(num_vertices, for_each_entry);
        } else {
            build_linked(num_entries, for_each_entry);
        }
    }

    /// Call `visit(net)` for every indexed net incident to a vertex in `pins`
    /// and remove these entries. `prefetch(net)` announces upcoming visits.
    template <Layout kLayout, typename Visit, typename Prefetch>
    HEDGESTREAM_ALWAYS_INLINE void consume(PinSpan pins, Visit visit,
                                           [[maybe_unused]] Prefetch prefetch) {
        for (std::int32_t i = 0; i < pins.size(); ++i) {
            const VertexId v = pins[i];
            const std::int32_t begin = head_[v];
            if constexpr (kLayout == Layout::Contiguous) {
                if (begin < 0) continue;
                if (i + 1 < pins.size()) {
                    const std::int32_t next_begin = head_[pins[i + 1]];
                    if (next_begin >= 0) prefetch_for_read(&nets_[next_begin]);
                }
                const std::int32_t end = end_[v];
                for (std::int32_t entry = begin; entry < end; ++entry) {
                    if (entry + kPrefetchDistance < end) prefetch(nets_[entry + kPrefetchDistance]);
                    visit(nets_[entry]);
                }
            } else {
                for (std::int32_t entry = begin; entry >= 0; entry = next_[entry])
                    visit(nets_[entry]);
            }
            head_[v] = kNone;
        }
    }

private:
    static constexpr std::int32_t kNone = -1;
    static constexpr std::int32_t kPrefetchDistance = 4;
    static constexpr std::int64_t kContiguousThreshold = std::int64_t{1} << 20;

    template <typename ForEachEntry>
    void build_linked(std::int64_t num_entries, ForEachEntry for_each_entry) {
        next_.resize(num_entries);
        std::int32_t entry = 0;
        for_each_entry([&](VertexId v, std::int32_t net) {
            nets_[entry] = net;
            next_[entry] = head_[v];
            head_[v] = entry++;
        });
    }

    template <typename ForEachEntry>
    void build_contiguous(VertexId num_vertices, ForEachEntry for_each_entry) {
        if (end_.empty()) end_.resize(num_vertices);
        // Count the entries per vertex in head_, then turn counts into ranges
        // that are filled back to front.
        touched_.clear();
        for_each_entry([&](VertexId v, std::int32_t /*net*/) {
            if (head_[v] == kNone) {
                head_[v] = 0;
                touched_.push_back(v);
            }
            ++head_[v];
        });
        std::int32_t range_end = 0;
        for (const VertexId v : touched_) {
            range_end += head_[v];
            end_[v] = range_end;
            head_[v] = range_end;
        }
        for_each_entry([&](VertexId v, std::int32_t net) { nets_[--head_[v]] = net; });
    }

    std::vector<std::int32_t> head_;  // per vertex: first entry, or kNone
    std::vector<std::int32_t> end_;   // per vertex, Contiguous: end of its range
    std::vector<std::int32_t> next_;  // per entry, Linked: next entry of the vertex
    std::vector<std::int32_t> nets_;  // per entry: net
    std::vector<VertexId> touched_;   // scratch of build_contiguous
};

}  // namespace hedgestream
