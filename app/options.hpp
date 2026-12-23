// Command line of the hedgestream program.
#pragma once

#include <stdexcept>
#include <string>
#include <vector>

#include "hedgestream/config.hpp"

namespace hedgestream::app {

/// Wrong usage of the command line; the message explains what is wrong.
class UsageError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

struct PartitionOptions {
    std::string input;
    std::string output;  ///< empty: do not write the partition
    std::int32_t passes = 5;
    bool stream = false;  ///< read the file net by net instead of preloading it
    Objective objective = Objective::Connectivity;
    Config config;  ///< without the instance size, which is known after reading
};

/// Expects the arguments after the program name.
PartitionOptions parse_partition_options(const std::vector<std::string>& args);

std::string usage(const std::string& program);

}  // namespace hedgestream::app
