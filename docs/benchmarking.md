# Benchmark protocol

Build Release on Linux or WSL2. On WSL, a Linux filesystem usually shortens configuration time. Use a quiet machine, record power and affinity settings, and repeat runs to assess host and thermal effects. The CLI does not pin threads or control frequency. CSV metadata includes CPU model when exposed by /proc/cpuinfo, logical concurrency, kernel, architecture, compiler, active configuration, global and configuration-specific CMake C++ flags and sanitizer selection. Target-specific options such as link-time optimization may require separate recording. Review custom flags for private paths before sharing data.

From the repository root, run the reference configuration with a fresh destination.

```sh
build-release/coreexec benchmark --threads 1,2,4,8 --tile 8,16,32,64 --warmup 2 --repeat 9 --output results/local/run.csv
python3 scripts/plot.py results/local/run.csv
build-release/coreexec reduction --size 1000,100000,10000000 --threads 1,2,4,8 --warmup 2 --repeat 9 --output results/local/sizes.csv
python3 scripts/plot.py results/local/sizes.csv --out results/local/sizes
```

Output files are replaced. Use distinct destinations for independent experiments. The default benchmark sizes are 256 square, 1,000,000 array elements, 500,000 increments per counter and 2,000 minimal tasks. A size list on benchmark overrides all four, so use individual commands for large sweeps. Matrix dimensions override the nominal size independently. CLI limits are 8192 per matrix dimension, 100 million array elements, one million scheduling tasks, 256 workers and 100,000 warm-ups or repetitions. Choose sizes and grain to fit memory, especially for many small tasks.

## Timing and validation

Each variant runs warm-ups followed by measured samples using steady_clock. CSV reports the median and unscaled median absolute deviation (MAD) in milliseconds. Validation follows the timer on every sample. Results are buffered until all checks pass. There is no randomization of variant order. Cache state, host load and CPU placement can favor a particular configuration. Variability across samples is descriptive, not a confidence interval.

- Matrix inputs use fixed seeds 42 and 17. Allocation and reference multiplication precede timing. Reset the output outside the timer to a value beyond the possible result range so missing writes fail validation. Compare every output element with the serial naive result. Integer-valued doubles stay exactly representable within the CLI bounds. Blocking includes output zeroing. Default parallel grain is the ceiling of rows divided by workers.
- Reduction inputs follow (index modulo 101) − 49. Check both kernels against the sum of complete periods and the arithmetic series for the tail. GCC and Clang builds use a compiler memory barrier before the serial sum to prevent reuse across iterations. Default grain is the ceiling of length divided by four times the worker count.
- Speedup is serial median divided by parallel median at the same size, kernel and tile. Efficiency divides speedup by workers. The plots use the naive matrix and reduction for scaling, and a separate chart for blocked variants. Compare serial naive and serial blocked directly for locality effects. The kernel also changes loop order, so this comparison cannot isolate cache misses.
- Counter trials use the same increments per task in both layouts. Timing includes allocation, initialization, scheduling and summing counters. Validate the total against workers times increments. Compare adjacent time divided by separated time **within** a worker count. Total work grows with worker count. Short tasks may not overlap.
- Scheduling submits a batch of tasks returning one and retrieves every future. Validate their sum. Tasks/s and ns/task measure end-to-end batch throughput and amortized cost, including futures and queueing. Use `scheduling --size 1` for submit-to-result latency. Pool construction and destruction are excluded throughout. Non-applicable speedup and throughput fields are blank.

## Optional profiling

```sh
bash scripts/profile.sh build-release/coreexec matrix --size 512 --threads 4 --tile 32
```

The wrapper probes events individually and skips unsupported or restricted ones. With none available, the workload still runs. Counters cover the entire process including setup, validation and every variant. Virtualized counters may be unavailable or multiplexed.

## Diagnostics

Run separate instrumented builds outside performance measurements. CMake 3.20 or newer supports the ctest --test-dir syntax below. With older versions run ctest from the build directory.

```sh
for mode in address undefined thread; do
  cmake -S . -B "build-$mode" -DCMAKE_BUILD_TYPE=Debug -DCOREEXEC_SANITIZER="$mode"
  cmake --build "build-$mode" -j 4
  ctest --test-dir "build-$mode" --output-on-failure
done
```
