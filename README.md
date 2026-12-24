# HedgeStream

[![License: MIT](https://img.shields.io/badge/License-MIT-yellow.svg)](LICENSE)
[![C++](https://img.shields.io/badge/C++-17-blue.svg)](https://isocpp.org/)
[![CMake](https://img.shields.io/badge/CMake-3.16+-064F8C.svg)](https://cmake.org/)
![Linux](https://img.shields.io/badge/Linux-supported-success.svg)
[![CI](https://github.com/KaHIP/HedgeStream/actions/workflows/ci.yml/badge.svg)](https://github.com/KaHIP/HedgeStream/actions/workflows/ci.yml)
[![arXiv](https://img.shields.io/badge/arXiv-2612.22993-b31b1b.svg)](https://arxiv.org/abs/2612.22993)
[![Heidelberg University](https://img.shields.io/badge/Heidelberg-University-c1002a)](https://www.uni-heidelberg.de)

<p align="center">
  <img src="logo/hedgestream-logo.svg" alt="HedgeStream logo" width="900">
</p>

**Balanced hypergraph partitioning in the hyperedge-stream model: partition hMetis files in a single
sequential pass, without converting them and without keeping them in memory.** Part of the
[KaHIP](https://github.com/KaHIP) organization.

## Table of contents

- [About](#about)
- [Results](#results)
- [Installation](#installation)
- [Running HedgeStream](#running-hedgestream)
  - [Which configuration should I use?](#which-configuration-should-i-use)
  - [Options](#options)
  - [Input format](#input-format)
  - [Output](#output)
- [Using the library](#using-the-library)
- [How it works](#how-it-works)
- [Limitations](#limitations)
- [Development](#development)
- [Citation](#citation)
- [License](#license)

## About

The balanced hypergraph partitioning problem asks for a division of the vertices of a hypergraph into
*k* blocks of nearly equal size such that few nets (hyperedges) span several blocks. It arises in
parallel sparse matrix computations, VLSI design, SAT solving and distributed data placement.

Multilevel partitioners such as hMetis, PaToH or KaHyPar compute the best partitions, but need the
whole hypergraph in memory. Streaming partitioners do not, but previous ones read the hypergraph
vertex by vertex, each with the list of its nets. Files in the common hMetis format store the
opposite, one net after the other, and have to be transposed first. HedgeStream reads them as they are:

- **No preprocessing.** One sequential pass over the hMetis file, or over any other source of nets.
- **Small state.** *O(n · t + k)* memory for *n* vertices and *t* = 5 sketch slots (40 to 44 bytes per
  vertex for *k* < 65536), plus a buffer with the pins of at most 16384 nets. The number of nets does not matter.
- **Fast.** A pass takes 72 nanoseconds per pin (median in our experiments) on one core.
- **Two objectives.** Connectivity, or the number of cut nets.
- **Always balanced.** No block exceeds (1 + ε)⌈n/k⌉ vertices.
- **Easy to embed.** A header-only C++17 core without dependencies.

## Results

Geometric means over 310 hypergraphs (circuits, sparse matrices, SAT formulas) and
*k* ∈ {2, 8, 32, 128, 512, 2048}, with ε = 3%. Improvements are relative to assigning vertices by
hashing (higher is better); times are medians and exclude reading the input:

| Algorithm | Model | Connectivity | Cut nets | Time per pin |
|---|---|---:|---:|---:|
| **HedgeStream**, 1 pass | net stream | **+537%** | **+144%** | 72 ns |
| **HedgeStream**, 3 passes | net stream | **+555%** | **+156%** | 140 ns |
| FREIGHT | vertex stream | +322% | +112% | 28 ns |
| Min-Max-N2P | vertex stream | +173% | +45% | 301 ns |
| SIGHP | in memory | +398% | +126% | 351 ns |
| HYPE | in memory | +274% | +85% | 564 ns |
| PaToH | in memory | +1578% | +584% | 1661 ns |

In short: HedgeStream computes the best partitions among the streaming algorithms. FREIGHT is about
three times faster per pin, but needs a transposed input. If the hypergraph fits into memory and
time does not matter, a multilevel partitioner such as PaToH is the better choice.

HedgeStream has partitioned files with up to 1.95 billion pins from disk: `sk-2005` (51 million
vertices, 44 million nets) takes about 3 GB of memory and 95 ns per pin, including reading the file.

<sub>Numbers from the [paper](https://arxiv.org/abs/2612.22993), for connectivity and cut nets with the
respective configuration of each algorithm; the time is that of the connectivity configuration.</sub>

## Installation

Requirements: Linux, CMake 3.16 or newer, and GCC (9 or newer) or Clang with C++17 support. There are
no other dependencies; Python 3 is only used by one of the tests.

```console
git clone https://github.com/KaHIP/HedgeStream.git
cd HedgeStream
cmake -S . -B build
cmake --build build --parallel
```

The program is then `build/hedgestream`. `cmake --install build --prefix <directory>` copies it to
`<directory>/bin`.

### Build options

| CMake option | Meaning | Default |
|---|---|---|
| `HEDGESTREAM_NATIVE` | Compile for the CPU of the build machine | `ON` if top level |
| `HEDGESTREAM_MAX_SKETCH_SLOTS` | Slots reserved per sketch, 1 to 16 | 5 |
| `HEDGESTREAM_PROFILE` | Count and print the work of each phase | `OFF` |
| `HEDGESTREAM_SANITIZE` | Sanitizers, e.g. `address,undefined` | |
| `HEDGESTREAM_BUILD_APP` | Build the command line program | `ON` if top level |
| `HEDGESTREAM_BUILD_TESTS` | Build the tests | `ON` if top level |

## Running HedgeStream

Partition one of the [examples](examples) into 8 blocks and write the result to `grid.part.8`:

```console
./build/hedgestream examples/grid.hgr 8 -p 1 -o grid.part.8
```

```
File:     examples/grid.hgr
Vertices: 4096
Edges:    4096
Format:   0
k=8, passes=1, eps=0.03, t=5

Read 4096 hyperedges, 20224 total pins

  Pass        Conn     CutNets    Imbal%    Time(ms)      ns/pin     Mem(KB)
----------------------------------------------------------------------------
     1         480         466     0.78%        1.4ms      70.3ns       160KB
COUNTERS moves_pass=542 moves_sweep=85 sweep_rounds=2 shortcut_share=0.013184

Block sizes:
       514     516     505     512     512     511     515     511
```

### Which configuration should I use?

| Goal | Options |
|---|---|
| Fastest, a single pass | `-p 1` |
| Input larger than the main memory | `--stream -p 1` |
| Best overall connectivity | `-p 3` |
| Better connectivity for large *k* | `-p 5` (default) |
| Fewest cut nets | `--cut -p 10` |

These are averages over the benchmark set above; on a single input, such as the small grid, fewer
passes can be better. For *k* = 2, one pass is usually best.

### Example runs

```console
# at most 1% imbalance, three passes
./build/hedgestream examples/grid.hgr 8 -p 3 -e 0.01 -o grid.part.8

# never hold the input in memory; computes the same partition
./build/hedgestream examples/grid.hgr 8 -p 1 --stream -o grid.part.8

# minimize the number of cut nets
./build/hedgestream examples/grid.hgr 8 -p 10 --cut -o grid.part.8

# read a compressed file through a pipe
gunzip -c graph.hgr.gz | ./build/hedgestream /dev/stdin 16 -o graph.part.16
```

A pipe can only be read once and is thus preloaded; `--stream` needs a file.

### Options

```
hedgestream <file.hgr> <k> [options]
```

| Option | Meaning | Default |
|---|---|---|
| `-p <passes>` | Passes over the nets | 5 |
| `-e <epsilon>` | Allowed imbalance: blocks hold at most (1 + ε)⌈n/k⌉ vertices | 0.03 |
| `-t <slots>` | Sketch slots per vertex, at most `HEDGESTREAM_MAX_SKETCH_SLOTS` | 5 |
| `-o <file>` | Write the partition | |
| `--stream` | Read the file in small chunks instead of preloading it; same partition | off |
| `--cut` | Optimize the number of cut nets instead of connectivity | off |

`hedgestream --help` also lists switches for individual components of the algorithm.

### Input format

HedgeStream reads the hMetis format. The first line contains the number of nets and the number of
vertices. Each further line lists the vertices of one net, counted from 1. Lines that start with `%`
are comments. [`examples/small.hgr`](examples/small.hgr) has four nets and seven vertices:

```
% Four nets, seven vertices
4 7
1 2
1 7 5 6
5 6 4
2 3 4
```

An optional third number in the first line announces weights of nets (1), vertices (10) or both (11).
They are accepted but ignored: the partitioner is unweighted. Nets with fewer than two pins are
ignored as well.

### Output

The file given with `-o` contains the block (0 to *k* - 1) of vertex *i* in line *i*.

The report on the terminal has one line per pass. `Conn` is the connectivity metric Σ(λ(e) − 1), where
λ(e) is the number of blocks that net *e* touches, and `CutNets` the number of nets with λ(e) > 1.
Both, and the imbalance, are only computed after the last pass. `Time` excludes reading the file. `Mem`
is the size of the vertex records and the main block arrays; it excludes a preloaded hypergraph and
the net buffer.

## Using the library

Add the repository to your CMake project, for example as a submodule in the directory `hedgestream`:

```cmake
add_subdirectory(hedgestream)
target_link_libraries(my_program PRIVATE hedgestream::hedgestream)
```

Then pass the nets to a `Partitioner`, one at a time:

```cpp
#include "hedgestream/hmetis_reader.hpp"
#include "hedgestream/partitioner.hpp"

const hedgestream::Hypergraph hypergraph = hedgestream::read_hmetis("graph.hgr");

hedgestream::Config config;  // the defaults are the recommended configuration
config.num_vertices = hypergraph.num_vertices();
config.num_nets = hypergraph.num_nets();  // an estimate is sufficient
config.num_blocks = 8;

// 8-bit block ids suffice for up to 255 blocks, see dispatch.hpp.
hedgestream::Partitioner<std::uint8_t> partitioner(config);
partitioner.begin_pass();
for (const hedgestream::PinSpan net : hypergraph) partitioner.add_net(net);
partitioner.end_pass();

const hedgestream::BlockIndex block = partitioner.block_of(0);
```

[`examples/library_example.cpp`](examples/library_example.cpp) is a complete program with several
passes and an evaluation of the result; it is built together with the tests.

`add_net()` accepts any `PinSpan`, so the nets can also come from a socket or a generator, and need not
be stored. Vertices without nets stay `kUnassigned`; `assign_isolated_vertices()` distributes them.

The kernel is compiled as part of your program, with your flags. For full speed, use
`-O3 -march=native` and, on Intel CPUs up to Cascade Lake, the branch alignment flag in
[CMakeLists.txt](CMakeLists.txt); together they matter by up to 10%. Always add `-ffp-contract=off`:
without it, partitions depend on the compiler and the CPU.

## How it works

<p align="center">
  <img src="docs/overview.svg" alt="Overview of the algorithm: nets are processed or buffered, update one small sketch per vertex, and a final sweep improves the partition" width="820">
</p>

1. **Placement.** The first net of a vertex assigns it to the block with most pins of that net,
   minus a [Fennel](https://doi.org/10.1145/2556195.2556213)-style penalty for large blocks.
2. **Sketching.** Exact affinities to all blocks would take *O(n · k)* memory. Instead, each vertex
   keeps a weighted [Misra-Gries](https://doi.org/10.1016/0167-6423(82)90012-0) summary of the
   blocks it is most connected to. Every net votes for the blocks that hold most of its pins.
3. **Moves.** Each net also re-evaluates its pins and moves them to better blocks. After the pass,
   sweeps over all vertices repeat this with the complete sketches, without reading the stream.
4. **Buffering.** Nets with few assigned pins carry little information. They wait in a bounded
   buffer that is processed in order of the fraction of assigned pins, updated on the fly.
5. **Restreaming.** Further passes keep the sketches, strengthen the penalty and skip nets that are
   internal to a block.

HedgeStream is deterministic. The same input and options give the same partition with GCC and Clang, on
Linux and macOS, and on all CPUs. Partitions differ from those of version 1.0.0, which did not guarantee
this; use the tag `v1.0` to reproduce the results of the paper.

## Limitations

- Weights of vertices and nets are ignored.
- HedgeStream is sequential.

## Development

```console
(cd build && ctest --output-on-failure)
```

[docs/DEVELOPMENT.md](docs/DEVELOPMENT.md) describes the structure of the code and the tests.
Contributions are welcome, see [CONTRIBUTING.md](CONTRIBUTING.md).

## Citation

If you use HedgeStream in your research, please cite the following paper:

```bibtex
@article{hedgestream2026,
  author     = {Christian Schulz},
  title      = {Balanced Hypergraph Partitioning in the Hyperedge-Stream Model},
  journal    = {CoRR},
  volume     = {abs/2612.22993},
  year       = {2026},
  url        = {https://arxiv.org/abs/2612.22993},
  doi        = {10.48550/arXiv.2612.22993},
  eprinttype = {arXiv},
  eprint     = {2612.22993}
}
```

## License

HedgeStream is free software under the [MIT License](LICENSE).

Developed by Christian Schulz, Heidelberg University.
