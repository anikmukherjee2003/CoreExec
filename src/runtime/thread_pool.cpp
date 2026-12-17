#include "coreexec/thread_pool.hpp"
#include <algorithm>

namespace coreexec {
namespace {
// A deep backlog sums overlapping queue delays. Their total can exhaust a
// signed duration much sooner than the underlying steady clock wraps.
using Duration = std::chrono::steady_clock::duration;
constexpr Duration accumulate_time(Duration total, Duration elapsed) {
    return elapsed > Duration::max() - total ? Duration::max() : total + elapsed;
}
static_assert(accumulate_time(Duration::max() - Duration{1}, Duration{2}) == Duration::max());
} // namespace

thread_local const ThreadPool *ThreadPool::current_ = nullptr;
thread_local std::size_t ThreadPool::worker_ = 0;
ThreadPool::ThreadPool(std::size_t workers, SchedulerType scheduler, std::size_t capacity,
                       bool timing)
    : scheduler_(scheduler), capacity_(capacity), timing_(timing),
      queues_(scheduler == SchedulerType::FIFO ? 1 : workers), counts_(workers) {
    if (scheduler != SchedulerType::FIFO && scheduler != SchedulerType::WorkStealing)
        throw std::invalid_argument("unknown scheduler");
    if (!workers)
        throw std::invalid_argument("worker count must be positive");
    threads_.reserve(workers);
    try {
        for (std::size_t i = 0; i < workers; ++i)
            threads_.emplace_back(&ThreadPool::run, this, i);
    } catch (...) {
        shutdown();
        throw;
    }
}
ThreadPool::~ThreadPool() {
    shutdown();
}

void ThreadPool::enqueue(std::function<void()> task) {
    {
        std::lock_guard lock(mutex_);
        if (closing_) {
            ++rejected_;
            throw std::runtime_error("pool is closed");
        }
        if (capacity_ && pending_ >= capacity_) {
            ++rejected_;
            throw QueueFull();
        }
        const auto target = scheduler_ == SchedulerType::FIFO ? 0
                            : is_worker()                     ? worker_
                                                              : next_++ % size();
        auto &slot = queues_[target].emplace_back();
        slot.invoke.swap(task);
        if (timing_)
            slot.queued = Clock::now();
        ++pending_;
        peak_ = std::max(peak_, pending_);
        ++submitted_;
    }
    ready_.notify_one();
}

// Called with mutex_ held and pending_ > 0. The same critical section covers
// finding a victim, claiming the task and updating queue accounting.
ThreadPool::Task ThreadPool::take(std::size_t worker) {
    Task task;
    --pending_;
    if (scheduler_ == SchedulerType::WorkStealing && !queues_[worker].empty()) {
        auto &local = queues_[worker];
        std::swap(task, local.back());
        local.pop_back();
    } else {
        std::size_t source = 0;
        if (scheduler_ == SchedulerType::WorkStealing) {
            source = (worker + 1) % size();
            while (queues_[source].empty()) {
                ++misses_;
                source = (source + 1) % size();
            }
            ++steals_;
        }
        auto &queue = queues_[source];
        std::swap(task, queue.front());
        queue.pop_front();
    }
    return task;
}

void ThreadPool::run(std::size_t index) {
    // Keep the marker through thread-local destruction. A destructor that
    // reenters shutdown must fail before waiting for its own join.
    current_ = this;
    worker_ = index;
    for (;;) {
        Task task;
        {
            std::unique_lock lock(mutex_);
            if (!closing_ && !pending_) {
                const auto before = timing_ ? Clock::now() : Clock::time_point{};
                ready_.wait(lock, [this] { return closing_ || pending_; });
                if (timing_)
                    idle_ = accumulate_time(idle_, Clock::now() - before);
            }
            if (!pending_)
                break;
            task = take(index);
        }
        const auto start = timing_ ? Clock::now() : Clock::time_point{};
        task.invoke();
        const auto finish = timing_ ? Clock::now() : Clock::time_point{};
        {
            std::lock_guard lock(mutex_);
            ++counts_[index];
            ++completed_;
            if (timing_) {
                latency_ = accumulate_time(latency_, start - task.queued);
                busy_ = accumulate_time(busy_, finish - start);
            }
        }
    }
}

void ThreadPool::shutdown() {
    if (is_worker())
        throw std::logic_error("worker cannot join its own pool");
    std::call_once(joined_, [this] {
        {
            std::lock_guard lock(mutex_);
            closing_ = true;
        }
        ready_.notify_all();
        for (auto &thread : threads_)
            thread.join();
    });
}

Statistics ThreadPool::statistics() const {
    std::lock_guard lock(mutex_);
    using namespace std::chrono;
    return {submitted_,
            pending_,
            submitted_ - completed_ - pending_,
            completed_,
            counts_,
            steals_,
            misses_,
            rejected_,
            peak_,
            duration_cast<nanoseconds>(idle_),
            duration_cast<nanoseconds>(busy_),
            duration_cast<nanoseconds>(latency_)};
}
} // namespace coreexec
