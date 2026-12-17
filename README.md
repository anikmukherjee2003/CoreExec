# CoreExec

CoreExec is a C++17 thread pool and CPU benchmarking toolkit for Linux and WSL2. It lets applications reuse worker threads and measure when scheduling costs, data layout and workload size affect parallel execution.

- Submit move-only callables, retrieve futures and inspect per-worker task counts.
- Partition index ranges with parallel_for and parallel_reduce.
- Compare rectangular matrix kernels, integer sums and atomic counter layouts.
- Export validated timings to CSV and render SVG charts with Python 3.

```mermaid
flowchart LR
    App[External application] --> Pool[ThreadPool]
    App --> Ranges[Range algorithms]
    CLI[CLI] --> Suite[Benchmark suite]
    Suite --> Kernels[Workloads]
    Kernels --> Ranges
    Ranges --> Pool
    Pool --> Queue[FIFO queue]
    Queue --> Workers[Persistent workers]
    Suite --> CSV[CSV]
    CSV --> Charts[Python SVG charts]
```

## Build and test

Use a C++17 compiler with standard filesystem support, CMake 3.16+ and POSIX threads. Python is only needed for plots. Run from the repository root in Bash on Linux or WSL2.

```sh
for mode in Debug Release; do
  dir="build-${mode,,}"
  cmake -S . -B "$dir" -DCMAKE_BUILD_TYPE="$mode" -DBUILD_TESTING=ON
  cmake --build "$dir" -j 4
  (cd "$dir" && ctest --output-on-failure)
done
```

## Quick start

```sh
build-release/coreexec info
build-release/coreexec matrix --size 512 --threads 4 --tile 32
build-release/coreexec matrix --rows 31 --inner 21 --cols 19 --threads 3 --tile 5
build-release/coreexec reduction --size 10000000 --threads 4
build-release/coreexec false-sharing --threads 4
build-release/coreexec scheduling --size 2000 --threads 1,2,4
build-release/coreexec benchmark --output results/run.csv
python3 scripts/plot.py results/run.csv
```

Use `--help` for defaults and `--chunk` to set rows or elements per task. Thread, size and tile lists run sweeps. The [measurement guide](docs/benchmarking.md) covers reproducibility, optional perf events and sanitizer builds.

## Library integration

```sh
cmake --install build-release --prefix "$PWD/install"
cmake -S examples -B build-example -DCMAKE_PREFIX_PATH="$PWD/install"
cmake --build build-example
build-example/example
```

Link an application target with the exported package.

```cmake
find_package(CoreExec 1 CONFIG REQUIRED)
target_link_libraries(my_app PRIVATE CoreExec::coreexec)
```

```cpp
#include <coreexec/coreexec.hpp>
#include <iostream>

int main() {
    coreexec::ThreadPool pool(4);
    auto answer = pool.submit([](int x) { return x * x; }, 7);
    std::cout << answer.get() << '\n';
    auto total = coreexec::parallel_reduce(pool, 0, 1000, 64, 0LL,
                                           [](std::size_t i) { return int(i); });
    std::cout << total << '\n';
}
```

## Post-audit benchmarks

The Release build ran on an Intel Core i5-13420H under WSL2 with GCC 15.2. Times are medians in milliseconds across nine samples after two warm-ups. Each speedup compares eight workers with the same serial algorithm and tile size.

| Workload | Serial | 4 workers | 8 workers | 8-worker speedup |
| --- | ---: | ---: | ---: | ---: |
| 256 × 256 naive multiplication | 23.414 | 7.107 | 4.960 | 4.72× |
| 256 × 256 blocked, tile 32 | 11.243 | 3.900 | 2.120 | 5.30× |
| Sum 1 million elements | 0.242 | 0.247 | 0.630 | 0.38× |
| Sum 10 million elements | 5.278 | 2.174 | 1.547 | 3.41× |

Eight workers took 2.60 times as long as serial to sum one million elements. At ten million elements, they finished 3.41 times as fast. The chart shows the naive matrix product and the one-million-element reduction.

![Post-audit speedup by worker count](results/audit/speedup.svg)

With 500,000 increments per task and eight workers, separating counters reduced median time from 108.962 ms to 11.641 ms. For batches of 2,000 trivial tasks, scheduling throughput fell from 533,082 tasks/s with one worker to 48,968 tasks/s with eight.

[Execution times](results/audit/median_ms.svg) · [Efficiency](results/audit/efficiency.svg) · [Matrix tiles](results/audit/tiles.svg) · [Counter layouts](results/audit/sharing.svg)

[Main sweep CSV](results/audit/run.csv) · [Reduction sweep CSV](results/audit/sizes.csv) · [Methodology](docs/benchmarking.md) · [Pre-audit analysis](docs/performance-analysis.md)

## Limits and lifecycle

The shared FIFO is unbounded. Fine-grained work can cost more to schedule than to compute. The pool drains on shutdown and rejects subsequent submissions. Keep borrowed objects alive until tasks finish. Never destroy a pool on its own worker. Blocking on nested futures can deadlock. The runtime provides no affinity control, cancellation or work stealing.

See the [API](docs/api-reference.md), [architecture](docs/architecture.md) and [concurrency contract](docs/concurrency.md). For changes, follow [CONTRIBUTING.md](CONTRIBUTING.md).

## License

CoreExec is licensed under the MIT License.
See LICENSE for details.
