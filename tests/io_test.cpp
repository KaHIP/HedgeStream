// Tests of readers, metrics and partition output.

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

#include "check.hpp"
#include "hedgestream/hmetis_reader.hpp"
#include "hedgestream/metrics.hpp"
#include "hedgestream/partition_io.hpp"

using namespace hedgestream;

namespace {

/// File with the given content, removed at the end of the scope.
class TemporaryFile {
public:
    explicit TemporaryFile(const std::string& content = "") {
        static int counter = 0;
        path_ = (std::filesystem::temp_directory_path() /
                 ("hedgestream_io_test_" +
                  std::to_string(std::filesystem::hash_value(std::filesystem::current_path())) +
                  "_" + std::to_string(counter++)))
                    .string();
        std::ofstream(path_) << content;
    }
    ~TemporaryFile() { std::remove(path_.c_str()); }
    TemporaryFile(const TemporaryFile&) = delete;
    TemporaryFile& operator=(const TemporaryFile&) = delete;

    const std::string& path() const { return path_; }

private:
    std::string path_;
};

using Nets = std::vector<std::vector<VertexId>>;

Nets nets_of(const Hypergraph& hypergraph) {
    Nets nets;
    for (const PinSpan net : hypergraph) nets.emplace_back(net.begin(), net.end());
    return nets;
}

Nets parse_hmetis(const std::string& content) {
    return nets_of(read_hmetis(TemporaryFile(content).path()));
}

void hmetis_formats() {
    const Nets expected = {{0, 1}, {3, 1, 2}};
    CHECK(parse_hmetis("2 4\n1 2\n4 2 3\n") == expected);
    CHECK(parse_hmetis("% comment\n\n2 4\n1 2\n% comment\n\n4 2 3") == expected);
    CHECK(parse_hmetis("2 4\r\n1 2 \r\n4 2 3\r\n") == expected);
    // Nets with fewer than two pins are dropped.
    CHECK(parse_hmetis("3 4\n1 2\n3\n4 2 3\n") == expected);
    // Net weights, and vertex weights that exceed the number of vertices.
    CHECK(parse_hmetis("2 4 1\n7 1 2\n9 4 2 3\n") == expected);
    CHECK(parse_hmetis("2 4 11\n7 1 2\n9 4 2 3\n1\n50\n1\n1\n") == expected);
    CHECK(parse_hmetis("2 4 10\n1 2\n4 2 3\n1\n50\n1\n1\n") == expected);
    CHECK(parse_hmetis("0 4\n").empty());
    CHECK(parse_hmetis("3 4\n1 2\n\n4 2 3\n") == expected);  // net without pins
}

void hmetis_errors() {
    CHECK_THROWS(read_hmetis("/nonexistent/file"), std::runtime_error);
    for (const char* content :
         {"", "% only a comment\n", "nonsense\n", "3\n", "1 0\n", "-1 4\n", "1 99999999999\n",
          "1 4\n1 5\n", "1 4\n0 1\n", "1 4\n-1 2\n", "1 4\n1 4294967298\n",
          "1 4\n1 -99999999999999999999999\n", "1 4\n1 2 x 3\n", "1 4\n1.5 2.5\n", "1 4 99\n1 2\n",
          "1 4 abc\n1 2\n", "1 4 1x\n1 2\n"})
        CHECK_THROWS(parse_hmetis(content), std::runtime_error);
}

void missing_nets_are_noticed() {
    HmetisReader truncated(TemporaryFile("3 4\n1 2\n").path());
    truncated.read_all();
    CHECK(truncated.num_missing_nets() == 2);
    HmetisReader complete(TemporaryFile("3 4\n1 2\n%\n\n4 2 3\n").path());
    complete.read_all();
    CHECK(complete.num_missing_nets() == 0);
}

void chunks_cover_the_file() {
    const TemporaryFile file("5 9\n1 2\n3\n3 4 5\n6 7\n8 9\n");
    HmetisReader reader(file.path());
    CHECK(reader.count_nets() == 4);
    for (const std::int64_t max_nets : {1, 3, 4, 100}) {
        reader.rewind();
        Hypergraph chunk;
        Nets all;
        bool more = true;
        while (more) {
            more = reader.read_chunk(chunk, max_nets, 1000);
            CHECK(chunk.num_nets() <= max_nets);
            for (auto& net : nets_of(chunk)) all.push_back(std::move(net));
        }
        CHECK((all == Nets{{0, 1}, {2, 3, 4}, {5, 6}, {7, 8}}));
    }
    reader.rewind();
    Hypergraph chunk;
    CHECK(reader.read_chunk(chunk, 100, 3) && chunk.num_nets() == 2);
}

void metrics_ignore_unassigned_pins() {
    Hypergraph hypergraph(5);
    for (const std::vector<VertexId>& net : Nets{{0, 1}, {0, 2, 3}, {0, 4}, {2, 3, 2}})
        hypergraph.add_net({net.data(), std::int32_t(net.size())});
    const std::vector<BlockIndex> partition = {0, 0, 1, 2, kUnassigned};
    const CutMetrics metrics =
        evaluate_cut(hypergraph, 3, [&](VertexId v) { return partition[v]; });
    CHECK(metrics.connectivity == 3);
    CHECK(metrics.cut_nets == 2);
}

void isolated_vertices_fill_the_lightest_blocks() {
    std::vector<BlockIndex> partition = {1, kUnassigned, 0,          kUnassigned,
                                         1, kUnassigned, kUnassigned};
    assign_isolated_vertices(partition, {1, 2, 0});
    CHECK((partition == std::vector<BlockIndex>{1, 2, 0, 0, 1, 2, 0}));

    const TemporaryFile file;
    write_partition(file.path(), {3, 1, 2});
    std::ifstream in(file.path());
    CHECK((std::string(std::istreambuf_iterator<char>(in), {}) == "3\n1\n2\n"));
    CHECK_THROWS(write_partition("/nonexistent/file", {1}), std::runtime_error);
}

}  // namespace

int main() {
    hmetis_formats();
    hmetis_errors();
    missing_nets_are_noticed();
    chunks_cover_the_file();
    metrics_ignore_unassigned_pins();
    isolated_vertices_fill_the_lightest_blocks();
    return check::summary();
}
