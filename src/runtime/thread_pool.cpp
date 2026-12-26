#include "coreexec/thread_pool.hpp"
#include <stdexcept>

namespace coreexec {
using namespace std;

thread_local const ThreadPool *ThreadPool::current_ = nullptr;

ThreadPool::ThreadPool(size_t workers) : counts_(workers) {
    if (!workers) {
        throw invalid_argument("worker count must be positive");
    }

    threads_.reserve(workers);
    try {
        for (size_t worker_index = 0; worker_index < workers; ++worker_index) {
            threads_.emplace_back(&ThreadPool::run, this, worker_index);
        }
    } catch (...) {
        shutdown();
        throw;
    }
}

ThreadPool::~ThreadPool() {
    shutdown();
}

void ThreadPool::enqueue(function<void()> task) {
    {
        lock_guard lock(mutex_);
        if (closing_) {
            throw runtime_error("pool is closed");
        }
        queue_.push(move(task));
        ++submitted_;
    }
    ready_.notify_one();
}

void ThreadPool::run(size_t worker_index) {
    // Keep the marker through thread-local destruction. A destructor that
    // reenters shutdown must fail before waiting for its own join.
    current_ = this;
    for (;;) {
        function<void()> task;
        {
            unique_lock lock(mutex_);
            ready_.wait(lock, [this] { return closing_ || !queue_.empty(); });
            if (queue_.empty()) {
                break;
            }
            task.swap(queue_.front());
            queue_.pop();
        }

        task();

        {
            lock_guard lock(mutex_);
            ++counts_[worker_index];
            ++completed_;
        }
    }
}

void ThreadPool::shutdown() {
    if (is_worker()) {
        throw logic_error("worker cannot join its own pool");
    }

    call_once(joined_, [this] {
        {
            lock_guard lock(mutex_);
            closing_ = true;
        }
        ready_.notify_all();
        for (auto &thread : threads_) {
            thread.join();
        }
    });
}

Statistics ThreadPool::statistics() const {
    lock_guard lock(mutex_);
    const auto queued = queue_.size();
    const auto active = submitted_ - completed_ - queued;
    return {submitted_, queued, active, completed_, counts_};
}
} // namespace coreexec
