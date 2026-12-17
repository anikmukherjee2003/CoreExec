# Public API

Include `<coreexec/coreexec.hpp>`. All names below are in `coreexec`.

| Call | Contract |
| --- | --- |
| `ThreadPool(n, scheduler, capacity, timing)` | Noncopyable owner. Defaults after n are SchedulerType::FIFO, 0 (unbounded), false. SchedulerType::WorkStealing selects worker deques. Zero workers or an unknown scheduler throws invalid_argument. |
| `pool.submit(f, args...)` | Returns std::future<R>. Decay-copies or moves inputs, invokes once as rvalues. Use std::ref for lvalues. QueueFull derives from runtime_error. Closure throws runtime_error. |
| `size(), is_worker(), statistics(), shutdown()` | Worker count, membership of calling thread, coherent snapshot, blocking drain. See [lifecycle](concurrency.md). |
| `parallel_for(pool, first, last, grain, fn)` | Calls fn(index) on the half-open size_t range. |
| `parallel_reduce(pool, first, last, grain, init, map, combine)` | Maps each index and folds partial values in chunk order. Default combine is std::plus<>. |
| `Matrix(m,n)` | Contiguous row-major doubles, initialized to zero. Dimensions must be positive. Unchecked access via a[i][j]. |
| `generate_matrix(m,n,seed)` | Deterministic mt19937 values from −8 through 8. |
| `multiply(a,b,out,pool,tile,rows_per_task)` | Overwrites distinct, correctly sized output. Defaults are nullptr (serial), 0 (naive), 1. Supply a positive tile for blocking. |
| `sum(data), sum(pool,data,grain)` | Sum an Array of int32_t into int64_t. All intermediate additions must fit. |
| `count_updates(pool, iterations, separated)` | One counter task per worker slot. Returns the total increments. |

## Task graphs

`TaskGraph::add(fn)` accepts a copyable nullary callable and returns a zero-based node ID scoped to that graph. Return void or a copyable value for storage in std::any. Callbacks persist between runs. `precede(a,b)` adds an edge from prerequisite a to dependent b. Out-of-range IDs throw out_of_range and duplicate edges throw invalid_argument. A self-edge is a cycle.

`graph.run(pool)` validates the entire graph before execution. Cycles throw invalid_argument even if there are runnable roots. Competing access and invocation from a worker of that pool throw logic_error. The synchronous call returns a vector of TaskResult in ID order, empty for an empty graph. A successful node has status `TaskStatus::Succeeded`. Its `get<T>()` returns the value by type. Wrong types and void results throw bad_any_cast.

A callback returning `std::any` stores that object as its result. Use `get<std::any>()` even when the returned object is empty. This keeps an empty value distinct from a void callback.

Callback exceptions and submission errors set `Failed` and retain an exception_ptr in `error`. Calling get rethrows that error. If any prerequisite failed or was skipped, the node becomes `Skipped` and get throws logic_error. Unrelated branches continue. Bounded pools do not retry rejected nodes. Use adequate capacity or an unbounded pool for wide graphs.

## Statistics

`statistics()` returns one pool-wide snapshot. Counters are cumulative since construction.

| Field | Meaning |
| --- | --- |
| submitted, completed | Accepted tasks and calls finished, including throwing calls |
| queued, peak_queued | Current and maximum pending tasks across all deques |
| active, per_worker | Claimed tasks awaiting completion accounting, and completed counts by worker index |
| rejected | Closure and capacity rejections, excluding errors preparing or allocating a task |
| steals, failed_steals | Remote claims and individual empty remote deque probes. Local misses and sleep are excluded. FIFO records zero. |
| scheduling_latency | Sum of enqueue-to-invocation delays for completed tasks |
| busy_time | Sum of wall time inside completed task invocations, including any blocking |
| idle_time | Sum of completed condition-variable waits including mutex reacquisition |

The final three fields are nanoseconds and remain zero when timing is disabled. Divide scheduling_latency by completed for the mean when completed is nonzero. Active calls and open waits contribute after they end. Read after shutdown for final timings. Summed worker times can exceed elapsed wall time. Cumulative times saturate at the maximum clock duration. A saturated total only gives a lower bound.

## Parallel algorithms

Algorithms block until submitted chunks finish, including on errors. A throwing chunk stops early. Other chunks can finish and side effects remain. An exception during submission takes precedence over pending task errors. Otherwise the first failure observed in chunk order propagates. A reversed range or zero grain throws invalid_argument. Empty ranges do no work and reduction returns init.

Each nonempty reduction chunk starts with its first mapped value converted to the accumulator type. Only the caller incorporates init, exactly once. Choose an associative combine that accepts both mapped values and partial accumulators. Floating-point regrouping can affect rounding.

Callbacks are passed by value and shared during invocation, including combine on caller and workers. They must tolerate concurrent calls. The loop and map callbacks receive a local copy of the index. Do not retain a reference to it or resize inputs or outputs in use. A reference returned by a submitted task must refer to storage that outlives its use by the future's consumer.

```cpp
coreexec::ThreadPool pool(4);
std::vector<int> data(10003);
coreexec::parallel_for(pool, 0, data.size(), 256,
                       [&](std::size_t i) { data[i] = int(i % 10); });
auto total = coreexec::parallel_reduce(pool, 0, data.size(), 512, 0LL,
                                      [&](std::size_t i) { return data[i]; });
```
