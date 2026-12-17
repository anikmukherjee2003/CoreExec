# Changelog

## Unreleased scheduler changes

- Retain FIFO by default and add work stealing, optional pending limits and timing statistics.
- Validate task graphs before execution and report per-node success, failure or skipped work.
- Add scheduler comparisons, graph and irregular workloads, CSV validation and plots.

## 1.0.0 (unreleased)

- Add a C++17 worker pool, futures, statistics and synchronous range algorithms.
- Add rectangular matrix kernels, integer reduction and a counter placement experiment.
- Add benchmark sweeps, CSV measurements, SVG plots and optional Linux perf profiling.
- Export the CMake package and add Linux tests and sanitizer configurations.
