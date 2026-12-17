# Scheduler comparison

## Runtime audit

**Both schedulers use one shared synchronization mutex per pool.** FIFO uses one deque. Work stealing uses a deque per worker, with local removal from the back and stealing from the front. Admission, victim selection, removal, accounting and closure all use the same mutex. Task bodies run outside it. These results compare placement and retrieval policies under that shared lock. They cannot establish how much time workers spent contending for it.

The two sweeps used the same Release build on WSL2 with 12 logical CPUs (i5-13420H) and GCC 15.2. Each sweep covered 120 combinations of workload, size and worker count. Two schedulers and two timing modes produced 480 rows per sweep. Every row reports the median and median absolute deviation of nine measurements after two warm-ups.

| Sweep | Worker order | FIFO faster | Stealing faster | Median FIFO time / stealing time |
| --- | --- | ---: | ---: | ---: |
| [First CSV](../results/runtime-audit/first.csv) | 1, 2, 4, 8, 12 | 50 | 70 | [1.034×](../results/runtime-audit/first/schedulers.svg) |
| [Reordered CSV](../results/runtime-audit/reordered.csv) | 4, 8, 12, 1, 2 | 61 | 59 | [0.997×](../results/runtime-audit/reordered/schedulers.svg) |

The table uses worker timing off. Each ratio divides the FIFO median by the stealing median for one matched case. The last column reports the median of those 120 ratios, giving each case equal weight.

Stealing had the lower median in both sweeps for 41 cases, FIFO for 32, and the ordering reversed for 47. For example, the four-worker, 256-node chain took 26.435 ms with FIFO and 21.873 ms with stealing in the first sweep. The reordered sweep measured 21.050 ms and 23.351 ms respectively. A chain exposes only one ready node at a time.

Neither scheduler showed a consistent overall advantage. The counts include small differences and do not test statistical significance. Changing the worker order also changes where a case falls in the rotation of scheduler and timing variants. Host load and worker placement can vary between runs. The sweeps do not isolate the cause of a reversal.

### Timing overhead

The median timing-on duration divided by timing-off duration was 1.020× for [FIFO](../results/runtime-audit/first/timing-fifo.svg) and 1.018× for [stealing](../results/runtime-audit/first/timing-stealing.svg) in the first sweep. The reordered sweep measured 1.024× for [FIFO](../results/runtime-audit/reordered/timing-fifo.svg) and 1.015× for [stealing](../results/runtime-audit/reordered/timing-stealing.svg). The charts show the reciprocal ratio, so values below 1 indicate slower execution with timing enabled.

### Reproduction

Run from the repository root after building Release. These commands keep local results separate from the published data. See the [measurement protocol](benchmarking.md#scheduler-comparisons) for workload definitions and timing boundaries.

```sh
build-release/coreexec benchmark --compare-schedulers --threads 1,2,4,8,12 --size 64,256 --tile 32 --chunk 1024 --warmup 2 --repeat 9 --output results/local/first.csv
build-release/coreexec benchmark --compare-schedulers --threads 4,8,12,1,2 --size 64,256 --tile 32 --chunk 1024 --warmup 2 --repeat 9 --output results/local/reordered.csv
python3 scripts/compare.py results/local/first.csv --out results/local/first
python3 scripts/compare.py results/local/reordered.csv --out results/local/reordered
```

## Archived scheduler comparison

This archived run used fixed variant order, staggered producer launches and prerequisite checks only in pooled graph runs. The [current protocol](benchmarking.md#scheduler-comparisons) rotates the order, gates producer starts and includes the same checks in the serial graph baseline. The archived speedups use the earlier baseline.

The [archived data](../results/schedulers/run.csv) cover 120 workload and worker combinations, each with FIFO and work stealing and with worker timing off and on. The 480 rows are from one GCC 15.2 Release build on WSL2, Linux 6.6.114.1, x86-64, 12 logical CPUs (i5-13420H). Each row has two warm-ups and nine measured samples.

### Four workers, size 256

Times are median milliseconds with median absolute deviation in parentheses. Worker timing was disabled. Speedup compares each policy to direct serial computation. Counts of steals include the warm-ups.

| Workload | FIFO | Stealing | FIFO speedup | Stealing speedup | Steals |
| --- | ---: | ---: | ---: | ---: | ---: |
| Naive matrix | 7.269 (0.481) | 7.022 (0.565) | 2.68× | 2.77× | 32 |
| Matrix tile 32 | 3.180 (0.337) | 3.216 (0.082) | 3.07× | 3.03× | 47 |
| Sum 1,048,576 elements | 0.710 (0.278) | 0.416 (0.026) | 0.77× | 1.31× | 271 |
| 32,768 steps per task | 8.384 (0.177) | 7.944 (0.142) | 3.76× | 3.97× | 83 |
| Four producers | 1.238 (0.083) | 1.065 (0.043) | 0.74× | 0.86× | 451 |
| Irregular fan-out | 0.998 (0.036) | 0.956 (0.085) | 1.72× | 1.80× | 2,277 |
| Chain | 22.435 (0.656) | 28.003 (1.591) | 0.04× | 0.03× | 2,369 |
| Fork and join | 5.172 (0.876) | 3.757 (1.167) | 0.17× | 0.24× | 1,434 |
| Independent nodes | 4.090 (1.065) | 3.566 (0.851) | 0.23× | 0.26× | 1,461 |
| Staged graph | 6.388 (0.571) | 5.406 (0.508) | 0.14× | 0.16× | 1,996 |

With clocks off, stealing recorded a lower median in 64 of 120 pairs. The median FIFO time divided by stealing time was 1.019. The difference for irregular fan-out at four workers was smaller than the stealing MAD. At 12 workers the same case took 5.575 ms on FIFO and 6.205 ms with stealing. On this host the larger worker count hurt both policies.

![Scheduler comparison](../results/schedulers/schedulers.svg)

### Interpreting overhead

A chain has one ready task at a time. Each completion must wake the coordinator before the next submission. A worker taking a task from a neighbor's deque counts as a steal even when no parallel work exists. The chain illustrates why many steals alone do not demonstrate useful load balancing. Direct serial computation also avoids graph validation, scheduling and prerequisite checks. Even the wide graph was slower than direct execution for these small node bodies.

For the large-task case with four workers and timing enabled, the stealing pool completed 707, 707, 722 and 680 calls per worker. It recorded 96.0% worker occupancy and 3.69 ms mean queue delay. The chain recorded 7.3% occupancy and 43.8 microseconds mean queue delay. A small queue delay is compatible with low occupancy when few tasks are ready.

Across the 120 matched timing pairs per scheduler, the median ratio of timing-on to timing-off duration was 1.019 for FIFO and 1.018 for stealing. In 52 cases per policy enabling clocks coincided with a lower median. These differences include run-to-run noise. The [FIFO timing chart](../results/schedulers/timing-fifo.svg) and [stealing timing chart](../results/schedulers/timing-stealing.svg) show the reciprocal ratios so values below one indicate a slowdown.

The scheduler order was fixed and workers were unpinned. Both policies serialize dispatch and accounting. The measurements cannot isolate lock contention, host scheduling, or cache effects. No hardware events were measured.
