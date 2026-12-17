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

## Scheduler comparisons

The original four studies accept `--scheduler fifo` or `--scheduler stealing`. Their CSVs retain the original fields and append scheduler. Use `scripts/plot.py` for these files. For the paired study, use a fresh output directory and the separate comparison renderer.

```sh
build-release/coreexec benchmark --compare-schedulers --threads 1,2,4,8,12 --size 64,256 --tile 32 --chunk 1024 --warmup 2 --repeat 9 --output results/local/paired.csv
python3 scripts/compare.py results/local/paired.csv --out results/local/paired
```

The comparison runs both policies, each with timing off and on. It rejects an additional `--scheduler`. The default file is `results/comparison.csv`. For individual diagnostic runs, `irregular` and `task-graph` accept a single scheduler and always enable timing. Supply `--output` to save those rows. The comparison renderer expects a complete paired file.

For each size N (3 to 1024, default 128), both policies run identical inputs. Standalone irregular and graph studies allow up to 100,000 nodes or tasks. The synthetic work unit is an unsigned 64-bit loop with a dependency between iterations. K is `--chunk`, default 1024, at most one million. The CSV grain field records the applicable unit below.

| Workload | Size and partitioning |
| --- | --- |
| matrix | N square, eight rows per task, naive then selected tiles. The row chunk can truncate a tile. |
| reduction | N × 4096 integers, 16,384 elements per chunk with a possible shorter tail |
| tiny, uniform, large | N tasks, respectively 1, K or 32K iterations per task |
| producers | Four external producers share N tasks of K iterations. A common gate opens after all four launches. Includes launch, synchronization and joining. The OS determines actual overlap. |
| irregular | A pool task submits N local children. Every seventeenth child starting at zero costs 16K iterations, others cost K. The parent counts as a scheduled task. |
| chain, fork_join, wide, staged | N nodes of K iterations. Respectively a chain, a root and join around N−2 siblings, independent nodes and layers of eight with two previous-layer inputs per node. A final layer can be partial. |

Each row uses a fresh pool reused for all its iterations. Timed work includes dispatch, execution and collecting results. Graph construction is outside the timer. Graph validation and coordinator handoffs are timed. The serial graph baseline runs the same node bodies in index order, including the same atomic prerequisite and completion operations. It omits graph management and dispatch. Every trial compares all outputs or the sum with the expected result. Graph runs also check node status and completion. Producer threads and graph coordination are additional to the configured workers.

The median, MAD, speedup, efficiency and tasks/s use measured iterations only. Tasks/s divides accepted tasks per trial by median seconds. Per-worker counts (space-separated), steals, failed probes and peak occupancy cover the entire pool lifetime including warm-ups. Latency is the mean queue delay in nanoseconds across all completed tasks. Utilization divides total invocation wall time by workers times elapsed time from before warm-up through validation and shutdown. This is a worker occupancy estimate, not CPU utilization. Timing-off rows leave these two fields blank. The CLI prints a summary and the CSV holds full metrics.

The four variants rotate in a balanced Latin square across successive workload and worker-count combinations. Over four combinations each variant occupies each position once, and each ordered pair occurs once as immediate neighbors. Within a single combination the samples for each variant still run together. Serial timing precedes the worker sweep. Order effects and host noise remain possible.

The renderer requires a complete comparison for each workload and worker count. It verifies consistent environment, repetitions, warm-ups and serial baselines, checks counts and timing fields, and recomputes throughput, speedup and efficiency. It plots FIFO median divided by stealing median with clocks off, then timing-off divided by timing-on for each policy. See [historical scheduler results](schedulers.md).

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
