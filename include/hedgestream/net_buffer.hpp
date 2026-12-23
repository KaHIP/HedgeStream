// Flat storage for nets whose processing has been deferred.
#pragma once

#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

#include "hedgestream/types.hpp"

namespace hedgestream {

class NetBuffer {
public:
    std::int32_t size() const { return static_cast<std::int32_t>(offsets_.size()) - 1; }
    bool empty() const { return size() == 0; }

    PinSpan operator[](std::int32_t net) const {
        return {pins_.data() + offsets_[net], offsets_[net + 1] - offsets_[net]};
    }

    /// Offsets are 32 bit wide; a net that does not fit requires a flush first.
    bool has_room_for(PinSpan net) const {
        return pins_.size() + static_cast<std::size_t>(net.size()) <= kMaxPins;
    }

    void append(PinSpan net) {
        pins_.insert(pins_.end(), net.begin(), net.end());
        offsets_.push_back(static_cast<std::int32_t>(pins_.size()));
    }

    void clear() {
        pins_.clear();
        offsets_.resize(1);
    }

private:
    static constexpr std::size_t kMaxPins = std::numeric_limits<std::int32_t>::max();

    std::vector<VertexId> pins_;
    std::vector<std::int32_t> offsets_ = {0};
};

}  // namespace hedgestream
