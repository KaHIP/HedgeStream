// Compact in-memory hypergraph: nets stored back to back in one pin array.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "hedgestream/types.hpp"

namespace hedgestream {

class Hypergraph {
public:
    /// Minimal iterator for range-based for loops, yielding PinSpan.
    class NetIterator {
    public:
        NetIterator(const Hypergraph* hypergraph, std::size_t net)
            : hypergraph_(hypergraph), net_(net) {}
        PinSpan operator*() const { return hypergraph_->net(net_); }
        NetIterator& operator++() {
            ++net_;
            return *this;
        }
        bool operator!=(const NetIterator& other) const { return net_ != other.net_; }

    private:
        const Hypergraph* hypergraph_;
        std::size_t net_;
    };

    explicit Hypergraph(VertexId num_vertices = 0) : num_vertices_(num_vertices) {}

    VertexId num_vertices() const { return num_vertices_; }
    std::int64_t num_nets() const { return static_cast<std::int64_t>(offsets_.size()) - 1; }
    std::int64_t num_pins() const { return static_cast<std::int64_t>(offsets_.back()); }

    PinSpan net(std::size_t index) const {
        return {pins_.data() + offsets_[index],
                static_cast<std::int32_t>(offsets_[index + 1] - offsets_[index])};
    }
    NetIterator begin() const { return {this, 0}; }
    NetIterator end() const { return {this, offsets_.size() - 1}; }

    void add_net(PinSpan net) {
        pins_.insert(pins_.end(), net.begin(), net.end());
        finish_net();
    }

    // Alternatively, nets are built pin by pin: add_pin()* followed by finish or discard.
    void add_pin(VertexId v) { pins_.push_back(v); }
    void finish_net() { offsets_.push_back(pins_.size()); }
    void discard_net() { pins_.resize(offsets_.back()); }
    /// Pins added since the last finished net.
    std::size_t open_pins() const { return pins_.size() - offsets_.back(); }

    /// Remove all nets, keep the allocated memory.
    void clear_nets() {
        pins_.clear();
        offsets_.resize(1);
    }

private:
    VertexId num_vertices_;
    std::vector<VertexId> pins_;
    std::vector<std::size_t> offsets_ = {0};
};

}  // namespace hedgestream
