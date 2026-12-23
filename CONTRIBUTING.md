# Contributing

Bug reports and pull requests are welcome. [docs/DEVELOPMENT.md](docs/DEVELOPMENT.md) explains the
structure of the code and the tests.

- **Style.** `clang-format -i` with the provided configuration. Names say what a thing is; comments
  say why it is that way.
- **Correctness.** `(cd build && ctest)` must pass, also with
  `-DHEDGESTREAM_SANITIZE=address,undefined`.
- **Same partitions.** Refactorings and optimizations must not change any partition: compare with the
  previous binary, `tests/cli_test.py build/hedgestream old/hedgestream`. Seemingly irrelevant
  details matter: the order in which floating-point operations are combined, and the order in which
  `std::sort` and `std::nth_element` leave equal elements. Changes that intentionally alter results
  need a quality evaluation.
- **Speed.** Compare changes to the kernel with the previous binary; ratios above 1 are slowdowns:

  ```sh
  scripts/compare_performance.py old/hedgestream build/hedgestream a.hgr b.hgr -- 512 -p 1
  ```

  Cover small and large *k*: the block id type changes at 256 and 65536 blocks.
- **New options** go into `Config` if they can be decided at run time without cost, and into `Policy`
  if the innermost loops depend on them.
