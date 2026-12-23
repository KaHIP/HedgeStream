// Sequential reader for hypergraphs in hMetis format.
#pragma once

#include <cstdint>
#include <fstream>
#include <string>

#include "hedgestream/hypergraph.hpp"

namespace hedgestream {

/// First line of an hMetis file: `<nets> <vertices> [format]`.
struct HmetisHeader {
    std::int64_t num_nets = 0;
    VertexId num_vertices = 0;
    std::int32_t format = 0;

    bool has_net_weights() const { return format % 10 == 1; }
    bool has_vertex_weights() const { return format / 10 == 1; }
};

/// Reads the nets of a file in chunks of bounded size, so that arbitrarily
/// large files can be streamed. Weights are skipped, nets with fewer than two
/// pins are dropped. All errors are reported as std::runtime_error.
class HmetisReader {
public:
    explicit HmetisReader(std::string path);

    const HmetisHeader& header() const { return header_; }

    /// Go back to the first net.
    void rewind();

    /// Replace the nets of `chunk` by the next ones of the file. Stops as soon
    /// as one of the limits is reached. Returns false once the file is
    /// exhausted; the chunk may hold the last nets even then.
    bool read_chunk(Hypergraph& chunk, std::int64_t max_nets, std::int64_t max_pins);

    /// All nets that have not been read yet. Together with the constructor this
    /// reads the file once and in order, so the input can also be a pipe.
    Hypergraph read_all();

    /// Nets announced in the header beyond the lines read so far. If positive at
    /// the end of the file, the file is truncated or its header is wrong.
    std::int64_t num_missing_nets() const { return header_.num_nets - body_lines_; }

    /// Number of nets with at least two pins; scans the file and rewinds.
    std::int64_t count_nets();

private:
    bool next_data_line();
    const char* skip_net_weight() const;
    [[noreturn]] void fail(const std::string& message) const;

    std::string path_;
    std::ifstream file_;
    std::string line_;
    std::int64_t line_number_ = 0;  // including comments and empty lines
    std::int64_t body_lines_ = 0;   // after the header, without comments
    HmetisHeader header_;
};

/// Read a whole hMetis file into memory.
Hypergraph read_hmetis(const std::string& path);

}  // namespace hedgestream
