# Concurrency contract

A pool owns a fixed set of joinable threads. Construction requires at least one worker. If creation fails, the constructor signals and joins the workers already started before rethrowing.

Submission builds a packaged task and future on the producer. The queue mutex orders insertion against closure. A successful insertion counts as acceptance. The submitting thread wakes one worker after releasing the mutex. Workers wait on a predicate that permits either work or closure, so spurious wakes are harmless. They dequeue FIFO, then invoke and destroy work outside the mutex. Start and completion order are unspecified.

Shutdown closes the queue, wakes every sleeper and joins after the queue drains. Concurrent shutdown callers synchronize through `std::call_once`. Concurrent submissions either enter the queue before closure or throw. Arguments may already have moved when submission fails. Exceptions from invoked functions reach their respective futures. No task cancellation or timeout is implied. A blocked task can prevent shutdown indefinitely.

The owner must keep the pool alive until all external member calls finish. Its destructor drains automatically. Never destroy a pool from one of its workers, including by releasing its last shared owner there. Self-destruction terminates the process. Explicit worker-side shutdown and blocking parallel primitives on the same pool throw `std::logic_error`. Workers can enqueue tasks, but waiting for nested futures can exhaust all workers. Cyclic waits between pools can also deadlock.

Worker identity remains set through thread-local cleanup. Calling shutdown from a worker's thread-local destructor also throws. An exception escaping a destructor during thread exit can terminate the process.

Statistics are snapshots under the queue mutex. Submitted equals queued plus active plus completed. Completed counts successful and throwing calls. A future can become ready just before the worker accounts for completion. Read after shutdown for final totals.

Reference captures, pointers and `std::ref` do not extend lifetimes. Synchronize shared writes and keep borrowed state live through its last use. Destroying a returned future does not wait for a submitted task.
