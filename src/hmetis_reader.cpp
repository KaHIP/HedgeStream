#include "hedgestream/hmetis_reader.hpp"

#include <cstdlib>
#include <cstring>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace hedgestream {

HmetisReader::HmetisReader(std::string path) : path_(std::move(path)) {
    rewind();
}

void HmetisReader::rewind() {
    file_ = std::ifstream(path_);
    line_number_ = 0;
    if (!file_) throw std::runtime_error("cannot open " + path_);
    if (!next_data_line()) fail("missing header");

    body_lines_ = 0;

    std::istringstream fields(line_);
    std::int64_t num_vertices = 0;
    if (!(fields >> header_.num_nets >> num_vertices))
        fail("header must be '<nets> <vertices> [format]'");
    header_.format = 0;
    if (!(fields >> std::ws).eof() && (!(fields >> header_.format) || !(fields >> std::ws).eof()))
        fail("invalid format field");
    if (header_.format / 10 > 1 || header_.format % 10 > 1 || header_.format < 0)
        fail("format must be 0, 1, 10 or 11");
    if (header_.num_nets < 0) fail("negative number of nets");
    if (num_vertices < 1 || num_vertices > std::numeric_limits<VertexId>::max())
        fail("unsupported number of vertices");
    header_.num_vertices = static_cast<VertexId>(num_vertices);
}

bool HmetisReader::read_chunk(Hypergraph& chunk, std::int64_t max_nets, std::int64_t max_pins) {
    chunk.clear_nets();
    while (chunk.num_nets() < max_nets && chunk.num_pins() < max_pins) {
        if (!next_data_line()) return false;

        // Lines with a single number are dropped below, whatever its value:
        // they are nets with one pin or the vertex weights after the last net.
        const char* cursor = skip_net_weight();
        bool in_range = true;
        while (true) {
            char* end = nullptr;
            const long pin = std::strtol(cursor, &end, 10);
            if (end == cursor) break;
            cursor = end;
            in_range = in_range && pin >= 1 && pin <= header_.num_vertices;
            chunk.add_pin(in_range ? static_cast<VertexId>(pin - 1) : 0);
        }
        cursor += std::strspn(cursor, " \t\r\v\f");
        if (*cursor != '\0') fail(std::string("unexpected character '") + *cursor + "'");
        if (chunk.open_pins() < 2) {
            chunk.discard_net();
            continue;
        }
        if (!in_range) fail("pin outside of [1, " + std::to_string(header_.num_vertices) + "]");
        chunk.finish_net();
    }
    return true;
}

Hypergraph HmetisReader::read_all() {
    Hypergraph hypergraph(header_.num_vertices);
    constexpr std::int64_t kNoLimit = std::numeric_limits<std::int64_t>::max();
    read_chunk(hypergraph, kNoLimit, kNoLimit);
    return hypergraph;
}

std::int64_t HmetisReader::count_nets() {
    rewind();
    std::int64_t count = 0;
    while (next_data_line()) {
        const char* cursor = skip_net_weight();
        int pins = 0;
        while (pins < 2) {
            char* end = nullptr;
            std::strtol(cursor, &end, 10);
            if (end == cursor) break;
            cursor = end;
            ++pins;
        }
        if (pins == 2) ++count;
    }
    rewind();
    return count;
}

/// Advance to the next line that is neither empty nor a comment.
bool HmetisReader::next_data_line() {
    while (std::getline(file_, line_)) {
        ++line_number_;
        if (!line_.empty() && line_[0] == '%') continue;
        ++body_lines_;  // an empty line can be a net without pins
        if (!line_.empty()) return true;
    }
    if (file_.bad()) fail("read error");
    return false;
}

const char* HmetisReader::skip_net_weight() const {
    const char* cursor = line_.c_str();
    if (!header_.has_net_weights()) return cursor;
    char* end = nullptr;
    std::strtol(cursor, &end, 10);
    return end;
}

void HmetisReader::fail(const std::string& message) const {
    throw std::runtime_error(path_ + ":" + std::to_string(line_number_) + ": " + message);
}

Hypergraph read_hmetis(const std::string& path) {
    return HmetisReader(path).read_all();
}

}  // namespace hedgestream
