// Where the nets of a pass come from: memory or a file read in chunks.
//
// Both sources have the same interface:
//     rewind()  go back to the first net
//     next()    the next chunk of nets, or nullptr at the end of the stream
#pragma once

#include <cstdint>

#include "hedgestream/hmetis_reader.hpp"
#include "hedgestream/hypergraph.hpp"

namespace hedgestream::app {

class MemorySource {
public:
    static constexpr bool kStreamsFile = false;

    explicit MemorySource(const Hypergraph& hypergraph) : hypergraph_(hypergraph) {}

    void rewind() { consumed_ = false; }
    const Hypergraph* next() {
        if (consumed_) return nullptr;
        consumed_ = true;
        return &hypergraph_;
    }

private:
    const Hypergraph& hypergraph_;
    bool consumed_ = false;
};

/// Holds one chunk at a time, so memory for the input is constant.
class FileSource {
public:
    static constexpr bool kStreamsFile = true;

    explicit FileSource(HmetisReader& reader)
        : reader_(reader), chunk_(reader.header().num_vertices) {}

    void rewind() {
        reader_.rewind();
        exhausted_ = false;
    }
    const Hypergraph* next() {
        if (exhausted_) return nullptr;
        exhausted_ = !reader_.read_chunk(chunk_, kMaxChunkNets, kMaxChunkPins);
        return &chunk_;
    }

private:
    static constexpr std::int64_t kMaxChunkNets = 4096;
    static constexpr std::int64_t kMaxChunkPins = std::int64_t{1} << 20;

    HmetisReader& reader_;
    Hypergraph chunk_;
    bool exhausted_ = false;
};

}  // namespace hedgestream::app
