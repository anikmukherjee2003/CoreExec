# Architecture

The installed library contains the runtime and numerical kernels. Template definitions live in public headers. The CLI parses configuration and calls a separate benchmark suite. The suite owns buffers, timers, validation and CSV export. Python consumes CSV offline. Neither the CLI nor Python participates in library initialization.

A single mutex protects queue membership, shutdown state and accounting. Keeping the queue private allows a single critical section for admission and counting. A copyable wrapper shares ownership of a move-only packaged task. This accommodates move-only user inputs with C++17 std::function at the cost of allocation and reference counting. The FIFO is unbounded. Backpressure belongs to the producer.

Parallel algorithms partition a half-open range into consecutive chunks, with a shorter last chunk when needed. They reserve one future per chunk before submitting work. This makes draining on error safe even when a later submission fails. Space is proportional to the number of chunks. Reduction uses a local accumulator per task and merges futures in order. No lock protects individual arithmetic operations.

Matrix tasks own disjoint output rows. The naive i-j-k traversal strides through the right operand. The blocked kernel subdivides rows, the shared dimension and columns, then streams across contiguous right-hand and output rows in the inner loop. Each row group is zeroed once. Tile size and row partitioning jointly bound reuse. Small row chunks can truncate tiles.

The counter experiment uses aligned blocks of eight adjacent or one isolated 64-bit atomic on the tested x86-64 configuration. Relaxed read-modify-write operations keep increments observable. The assumed 64-byte coherence line, atomic representation and lock-free behavior are hardware dependent. Tasks have distinct counters but no guaranteed CPU placement. See [measurement limitations](benchmarking.md).
