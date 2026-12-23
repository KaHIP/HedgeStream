// Fennel-style size penalty: alpha * gamma * |B|^(gamma - 1).
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include "hedgestream/compiler.hpp"
#include "hedgestream/config.hpp"

namespace hedgestream {

class FennelPenalty {
public:
    FennelPenalty(const Config& config, std::int64_t max_block_size)
        : gamma_(config.gamma), temper_(config.temper_alpha) {
        const double n = config.num_vertices;
        const double m = double(config.num_nets > 0 ? config.num_nets : config.num_vertices);
        alpha_ = 0.7 * std::sqrt(double(config.num_blocks)) * m / std::pow(n, gamma_);

        const double exponent = gamma_ - 1.0;
        max_power_ = std::pow(double(max_block_size), exponent);
        // No block can hold more than all vertices, whatever epsilon allows.
        const std::int64_t largest = std::min<std::int64_t>(max_block_size, config.num_vertices);
        power_.resize(largest + 2);
        for (std::int64_t size = 0; size <= largest + 1; ++size)
            power_[size] = std::pow(double(size), exponent);
    }

    /// The factor alpha * gamma of the given pass.
    double scale(std::int32_t pass) const {
        const double alpha = temper_ ? alpha_ * (1.0 + 0.3 * pass) : alpha_;
        return alpha * gamma_;
    }

    /// |B|^(gamma - 1) for a block of the given size.
    HEDGESTREAM_ALWAYS_INLINE double power(std::int64_t block_size) const {
        return power_[block_size];
    }

    /// power(max_block_size), also if no block can become that large.
    double max_power() const { return max_power_; }

private:
    double gamma_;
    bool temper_;
    double alpha_;
    double max_power_;
    std::vector<double> power_;
};

}  // namespace hedgestream
