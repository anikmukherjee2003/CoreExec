# Concurrency contract

A pool owns a fixed set of joinable threads. Construction requires at least one worker. If creation fails, the constructor signals and joins the workers already started before rethrowing.

Submission builds a packaged task and future on the producer. The queue mutex orders insertion against closure. A successful insertion counts as acceptance. The submitting thread wakes one worker after releasing the mutex. Workers sleep on the condition variable until the pool closes or the global pending count becomes positive. Spurious wakes recheck that predicate. Start and completion order are unspecified.

## Task placement and ownership

- FIFO appends to one shared deque and removes the oldest entry.
- Work stealing gives each worker a logical deque. A submission from a worker of this pool appends to its own back. Other producers, including workers of another pool, append round-robin. An owner takes its newest entry first. If empty, it scans neighbors in increasing circular order and takes the oldest entry of the first nonempty victim.
- One pool mutex covers all deques, counts and the closing flag. Workers only scan when a task is known to exist. The scan and removal happen atomically with respect to other workers. A successful claim releases one capacity slot immediately. No other queue lock is needed. This trades concurrent queue access for a simple global capacity invariant and coherent snapshots. Victim scans take up to O(workers) probes. Local work can starve older entries under sustained input. There is no fairness bound.
- The queue entry owns a wrapper around the shared packaged task. A worker swaps it out before removal and invokes and destroys the wrapper outside the lock. The future may retain shared state and captures. Callers remain responsible for borrowed resources.

Capacity zero means unbounded. A full pool throws `QueueFull` without waiting for space. Submission still takes the mutex and may allocate before admission. Closed pools reject before checking capacity. There are no sleeping producers to release at shutdown. A rejected submission has no future and may have consumed moved arguments.

## Shutdown

Shutdown closes the queue, wakes every sleeper and joins after the queue drains. Concurrent shutdown callers synchronize through `std::call_once`. Concurrent submissions either enter the queue before closure or throw. Arguments may already have moved when submission fails. Exceptions from invoked functions reach their respective futures. No task cancellation or timeout is implied. A blocked task can prevent shutdown indefinitely.

The owner must keep the pool alive until all external member calls finish. Its destructor drains automatically. Never destroy a pool from one of its workers, including by releasing its last shared owner there. Self-destruction terminates the process. Explicit worker-side shutdown and blocking parallel primitives on the same pool throw `std::logic_error`. Workers can enqueue tasks, but waiting for nested futures can exhaust all workers. Cyclic waits between pools can also deadlock.

Worker identity remains set through thread-local cleanup. Calling shutdown from a worker's thread-local destructor also throws. An exception escaping a destructor during thread exit can terminate the process.

Statistics are snapshots under the queue mutex. Submitted equals queued plus active plus completed. Completed counts successful and throwing calls. A future can become ready just before the worker accounts for completion. Read after shutdown for final totals.

Reference captures, pointers and `std::ref` do not extend lifetimes. Synchronize shared writes and keep borrowed state live through its last use. Destroying a returned future does not wait for a submitted task.

## Graph synchronization

`run` holds the graph's exclusive guard for its entire duration. Concurrent mutation and competing runs use a non-waiting lock attempt and throw on contention. A worker executes a ready callback and publishes its result through the completion mutex. Only the calling coordinator updates dependency counts. The coordinator releases the completion mutex before submitting more work. Pool workers never acquire the graph guard to report completion.

Publication followed by the child submission makes prior writes visible to the child. Independent nodes must synchronize conflicting access themselves. The caller waits until every node is terminal before releasing graph state. Keep the graph, pool and captured resources alive through return. An explicit concurrent pool shutdown drains accepted callbacks. Later submissions can fail, including successors of successful nodes. No graph worker waits for prerequisites. User callbacks that wait for one another can still hang.
