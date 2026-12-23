#include "options.hpp"

#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <limits>

namespace hedgestream::app {
namespace {

template <typename Int>
Int parse_integer(const std::string& option, const std::string& text) {
    char* end = nullptr;
    errno = 0;
    const long long value = std::strtoll(text.c_str(), &end, 10);
    if (text.empty() || *end != '\0' || errno != 0 || value < std::numeric_limits<Int>::min() ||
        value > std::numeric_limits<Int>::max())
        throw UsageError("invalid integer '" + text + "' for " + option);
    return static_cast<Int>(value);
}

double parse_real(const std::string& option, const std::string& text) {
    char* end = nullptr;
    const double value = std::strtod(text.c_str(), &end);
    // The build assumes finite arithmetic, so compare instead of std::isfinite.
    const bool is_number =
        !text.empty() && *end == '\0' && text.find_first_of("nN") == std::string::npos;
    if (!is_number) throw UsageError("invalid number '" + text + "' for " + option);
    return value;
}

BlockIndex parse_num_blocks(const std::string& text) {
    const auto num_blocks = parse_integer<BlockIndex>("<k>", text);
    if (num_blocks < 2) throw UsageError("k must be >= 2");
    return num_blocks;
}

std::int32_t parse_passes(const std::string& text) {
    const auto passes = parse_integer<std::int32_t>("-p", text);
    if (passes < 1) throw UsageError("the number of passes must be >= 1");
    return passes;
}

/// Iterates over arguments of the forms `--flag`, `--name=value`, `-x value`.
class ArgumentReader {
public:
    ArgumentReader(const std::vector<std::string>& args, std::size_t first)
        : args_(args), next_(first) {}

    bool next() {
        if (next_ >= args_.size()) return false;
        current_ = args_[next_++];
        return true;
    }

    bool is(const char* flag) const { return current_ == flag; }

    /// If the argument is `<name>=<value>`, store the value.
    bool has_value(const std::string& name, std::string& value) const {
        if (current_.compare(0, name.size() + 1, name + "=") != 0) return false;
        value = current_.substr(name.size() + 1);
        return true;
    }

    /// The argument that follows the current one.
    const std::string& following() {
        if (next_ >= args_.size()) throw UsageError("missing value for " + current_);
        return args_[next_++];
    }

    void warn_ignored() const {
        std::cerr << "Warning: ignoring unknown argument '" << current_ << "'\n";
    }

private:
    const std::vector<std::string>& args_;
    std::size_t next_;
    std::string current_;
};

}  // namespace

PartitionOptions parse_partition_options(const std::vector<std::string>& args) {
    if (args.size() < 2) throw UsageError("expected an input and the number of blocks");
    PartitionOptions options;
    Config& config = options.config;
    options.input = args[0];
    config.num_blocks = parse_num_blocks(args[1]);

    ArgumentReader reader(args, 2);
    std::string value;
    while (reader.next()) {
        // General
        if (reader.is("-p")) options.passes = parse_passes(reader.following());
        else if (reader.is("-e")) config.epsilon = parse_real("-e", reader.following());
        else if (reader.is("-t"))
            config.sketch_slots = parse_integer<std::int32_t>("-t", reader.following());
        else if (reader.is("-o")) options.output = reader.following();
        else if (reader.is("--stream")) options.stream = true;
        // Objective
        else if (reader.is("--conn")) options.objective = Objective::Connectivity;
        else if (reader.is("--cut")) options.objective = Objective::CutSquared;
        else if (reader.is("--cut-binary")) options.objective = Objective::CutBinary;
        else if (reader.is("--cut-blend")) options.objective = Objective::CutBlend;
        // Algorithm components
        else if (reader.is("--no-buffer")) config.use_buffer = false;
        else if (reader.is("--no-credit")) config.use_home_credit = false;
        else if (reader.is("--no-cap")) config.strict_placement_cap = false;
        else if (reader.is("--no-largenet")) config.use_large_net_rules = false;
        else if (reader.is("--reset-sketches")) config.keep_sketches = false;
        else if (reader.is("--no-skip-internal")) config.skip_internal_nets = false;
        else if (reader.has_value("--buffer-cap", value))
            config.buffer_capacity = parse_integer<std::int32_t>("--buffer-cap", value);
        else if (reader.has_value("--theta", value))
            config.buffer_threshold = parse_real("--theta", value);
        else if (reader.has_value("--cand-cap", value))
            config.candidate_cap = parse_integer<std::int32_t>("--cand-cap", value);
        else if (reader.has_value("--sweep-rounds", value))
            config.sweep_rounds = parse_integer<std::int32_t>("--sweep-rounds", value);
        else if (reader.has_value("--flush-order", value)) {
            if (value == "sorted") config.flush_order = FlushOrder::SortedOnce;
            else if (value == "incremental") config.flush_order = FlushOrder::Incremental;
            else throw UsageError("--flush-order must be incremental or sorted");
        } else reader.warn_ignored();
    }
    return options;
}

std::string usage(const std::string& program) {
    return "Usage: " + program + " <file.hgr> <k> [options]\n" + R"(
Options:
  -p <passes>          Number of streaming passes (default: 5)
  -e <epsilon>         Balance tolerance (default: 0.03)
  -t <slots>           Sketch slots per vertex (default: 5)
  -o <file>            Write the partition, one block id per line
  --stream             Read the file net by net instead of preloading it
  --cut                Optimize cut nets instead of connectivity

Algorithm components (for ablation studies):
  --cut-binary, --cut-blend   Alternative vote weights
  --buffer-cap=<nets>         Buffer capacity (default: 16384)
  --theta=<fraction>          Buffer nets with fewer assigned pins (default: 0.7)
  --flush-order=<order>       incremental (default) or sorted
  --cand-cap=<blocks>         Voting blocks per net, 0 = all (default: 2)
  --sweep-rounds=<rounds>     Final sweep rounds, 0 = off (default: 20)
  --no-buffer                 Process every net on arrival
  --no-credit                 No home credit for internal nets
  --no-cap                    Place new vertices up to the balance limit
  --no-largenet               No special rules for large nets
  --reset-sketches            Start every pass with empty sketches
  --no-skip-internal          Reprocess internal nets when restreaming
)";
}

}  // namespace hedgestream::app
