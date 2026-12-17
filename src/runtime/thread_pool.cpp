#include "coreexec/thread_pool.hpp"
#include <stdexcept>

namespace coreexec {
thread_local const ThreadPool *ThreadPool::current_ = nullptr;
ThreadPool::ThreadPool(std::size_t workers) : counts_(workers) {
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
        if (closing_)
            throw std::runtime_error("pool is closed");
        queue_.push(std::move(task));
        ++submitted_;
    }
    ready_.notify_one();
}

void ThreadPool::run(std::size_t index) {
    // Keep the marker through thread-local destruction. A destructor that
    // reenters shutdown must fail before waiting for its own join.
    current_ = this;
    for (;;) {
        std::function<void()> task;
        {
            std::unique_lock lock(mutex_);
            ready_.wait(lock, [this] { return closing_ || !queue_.empty(); });
            if (queue_.empty())
                break;
            task.swap(queue_.front());
            queue_.pop();
        }
        task();
        {
            std::lock_guard lock(mutex_);
            ++counts_[index];
            ++completed_;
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
    return {submitted_, queue_.size(), submitted_ - completed_ - queue_.size(), completed_,
            counts_};
}
} // namespace coreexec
