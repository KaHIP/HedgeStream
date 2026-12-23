# Development notes

How the code is organized and tested.
See [CONTRIBUTING.md](../CONTRIBUTING.md) for the rules for changes.

## Code structure

```
include/hedgestream/        Partitioner (header-only templates)
  partitioner.hpp             streaming interface, net processing, sweeps
  config.hpp                  run-time parameters and compile-time policy
  affinity_sketch.hpp         Misra-Gries sketch of one vertex
  slot_adaptation.hpp         strategies for the sketch size
  block_loads.hpp             block sizes with O(1) access to the lightest block
  fennel_penalty.hpp          size penalty
  net_buffer.hpp              storage of deferred nets
  buffer_flush.hpp            processing order of deferred nets, using
    fill_queue.hpp              a bucket queue over assigned pin fractions and
    incidence_index.hpp         an index from vertices to buffered nets
  dispatch.hpp                run-time parameters to template arguments
  hypergraph.hpp, metrics.hpp, *_reader.hpp, partition_io.hpp
src/                        File formats
app/                        Command line program
examples/                   Small instances and a library example
tests/                      Unit and end-to-end tests
scripts/                    Performance comparison of two binaries
```

Two choices are resolved at compile time because they affect the innermost loops: the width of
block ids (8, 16 or 32 bits, by *k*) and the `Policy` (objective, eviction rule, pin sampling). In
addition, nets with two, three and four pins have their own unrolled instantiations.

## Tests

```sh
(cd build && ctest --output-on-failure)
```

The unit tests cover the data structures, the readers, and the partitioner with all policies.
`cli_test.py` (requires Python 3) runs the program with every option on generated instances, and
checks the partitions and the reported quality independently.

Partitions are deterministic for a given binary. As in all floating-point code, compilers and target
CPUs (fused multiply-add) may round differently, and standard libraries order equal elements
differently in `std::sort` and `std::nth_element`. Different builds can thus yield different partitions.

## Comparing two versions

Optimizations and refactorings should not change any partition. Both scripts take the binary of an
earlier version:

```sh
tests/cli_test.py build/hedgestream old/hedgestream     # same partitions for all options?
scripts/compare_performance.py old/hedgestream build/hedgestream a.hgr b.hgr -- 512 -p 1
```

The second one reports the ratios of the kernel times and also compares the partitions. Compile both
versions with the same compiler and flags. Single measurements vary by several percent; pass the same
binary twice to see the noise of a machine.
