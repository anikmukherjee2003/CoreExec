# Contributing

Build and test Debug and Release as described in the README. Format touched C++ files with clang-format using the repository configuration. Add a regression test for behavior changes. For synchronization changes, run the separate sanitizer configurations in [benchmarking.md](docs/benchmarking.md) and describe any platform constraints.

Include the commands, environment, medians and variability for performance changes. Compare equivalent work and retain correctness checks. Keep generated builds and unrelated local measurements out of changes. Discuss public API changes before opening a large pull request.
