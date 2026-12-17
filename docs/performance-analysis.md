# Reference run

See the [paired scheduler study](schedulers.md) for the extended runtime and the [post-audit baseline](../README.md#baseline-measurements-after-the-v10-audit) for the later FIFO measurements.

These measurements predate the audit changes to matrix output initialization and reduction validation. The commands in the measurement guide repeat the same configurations with the current checks. The extra output writes outside the timer can affect cache state.

The [main sweep](../results/reference/run.csv) contains 42 configurations. The [reduction sweep](../results/reference/sizes.csv) adds 15. Each row records the median and median absolute deviation (MAD) of nine validated samples after two warm-ups. See [commands and methodology](benchmarking.md). All times below are milliseconds.

The host exposed 12 logical CPUs on an Intel Core i5-13420H running Ubuntu under WSL2, Linux 6.6.114.1, x86-64. GCC 15.2 compiled Release with -O3 -DNDEBUG. Workers were unpinned. No hardware counters were available. These results describe one session.

## Matrix multiplication

| 256 square | Serial median (MAD) | 4 workers | 8 workers | 8-worker speedup |
| --- | ---: | ---: | ---: | ---: |
| Naive | 24.077 (1.048) | 7.737 | 5.196 | 4.63× |
| Tile 8 | 15.204 (0.987) | 5.945 | 3.430 | 4.43× |
| Tile 16 | 9.387 (1.097) | 3.538 | 2.810 | 3.34× |
| Tile 32 | 10.718 (0.424) | 3.273 | 2.404 | 4.46× |
| Tile 64 | 9.518 (0.771) | 3.835 | 2.249 | 4.23× |

Serial tile 16 took about 39% of the naive time. The difference between serial tiles 16 and 64 was smaller than either MAD. At eight workers, each task owned 32 rows, so tile 64 still covered at most 32 rows per task. Changing tile size affects several dimensions of reuse. No single optimum follows from these timings.

![Tile sweep](../results/reference/tiles.svg)

## Reduction

At 100,000 elements, serial took 0.0245 ms and four workers took 0.356 ms. At a million, four workers reached 1.28× speedup, while eight took 0.673 ms against 0.269 ms serial. At ten million, eight workers reached 5.73× speedup and 71.6% efficiency. Increasing worker count also increases the default task count. Larger chunks amortize queue and future costs. The data do not isolate scheduling from memory bandwidth or host scheduling effects.

## Atomic increments

Each trial performed 500,000 relaxed increments per task. At four workers adjacent counters took 53.090 ms (MAD 1.204) against 10.554 ms (MAD 0.698) separated, a 5.03× ratio. One worker was slightly faster with adjacent storage, 4.764 versus 5.816 ms. A single task cannot exhibit inter-task false sharing. At eight workers the ratio reached 7.68×, consistent with contention on shared cache lines.

![Counter sweep](../results/reference/sharing.svg)

## Scheduling

For 2,000 trivial futures, two workers sustained 453,875 tasks/s with a median batch time of 4.406 ms (MAD 0.445). Four workers managed 47,480 tasks/s at 42.123 ms (MAD 3.426). The abrupt throughput drop warrants retesting on native Linux before drawing conclusions about the queue. The experiment includes producer overhead, wakeups, future handling and mutex contention. It does not attribute time to individual causes.
