# Public API

Include `<coreexec/coreexec.hpp>`. All names below are in `coreexec`.

| Call | Contract |
| --- | --- |
| `ThreadPool(n)` | Noncopyable owner of n workers. Zero throws invalid_argument. |
| `pool.submit(f, args...)` | Returns std::future<R>. Decay-copies or moves inputs, invokes once as rvalues. Use std::ref for lvalues. Closed pools throw runtime_error. |
| `size(), is_worker(), statistics(), shutdown()` | Worker count, membership of calling thread, coherent snapshot, blocking drain. See [lifecycle](concurrency.md). |
| `parallel_for(pool, first, last, grain, fn)` | Calls fn(index) on the half-open size_t range. |
| `parallel_reduce(pool, first, last, grain, init, map, combine)` | Maps each index and folds partial values in chunk order. Default combine is std::plus<>. |
| `Matrix(m,n)` | Contiguous row-major doubles, initialized to zero. Dimensions must be positive. Unchecked access via a[i][j]. |
| `generate_matrix(m,n,seed)` | Deterministic mt19937 values from −8 through 8. |
| `multiply(a,b,out,pool,tile,rows_per_task)` | Overwrites distinct, correctly sized output. Defaults are nullptr (serial), 0 (naive), 1. Supply a positive tile for blocking. |
| `sum(data), sum(pool,data,grain)` | Sum an Array of int32_t into int64_t. All intermediate additions must fit. |
| `count_updates(pool, iterations, separated)` | One counter task per worker slot. Returns the total increments. |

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
