#pragma once
#include <chrono>
#include <condition_variable>
#include <deque>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

namespace coreexec {
enum class SchedulerType { FIFO, WorkStealing };
struct QueueFull : std::runtime_error {
    QueueFull() : std::runtime_error("pool queue is full") {}
};
struct Statistics {
    std::size_t submitted, queued, active, completed;
    std::vector<std::size_t> per_worker;
    std::size_t steals, failed_steals;
    std::size_t rejected, peak_queued;
    std::chrono::nanoseconds idle_time, busy_time, scheduling_latency;
};

class ThreadPool {
  public:
    explicit ThreadPool(std::size_t workers, SchedulerType scheduler = SchedulerType::FIFO,
                        std::size_t capacity = 0, bool timing = false);
    ~ThreadPool();
    ThreadPool(const ThreadPool &) = delete;
    ThreadPool &operator=(const ThreadPool &) = delete;

    template <class F, class... Args> auto submit(F &&fn, Args &&...args) {
        using R = std::invoke_result_t<std::decay_t<F>, std::decay_t<Args>...>;
        auto work = std::make_shared<std::packaged_task<R()>>(
            [f = std::forward<F>(fn), values = std::tuple<std::decay_t<Args>...>(
                                          std::forward<Args>(args)...)]() mutable -> R {
                return std::apply(std::move(f), std::move(values));
            });
        auto result = work->get_future();
        enqueue([work] { (*work)(); });
        return result;
    }
    void shutdown();
    std::size_t size() const noexcept { return counts_.size(); }
    bool is_worker() const noexcept { return current_ == this; }
    Statistics statistics() const;

  private:
    void enqueue(std::function<void()> task);
    using Clock = std::chrono::steady_clock;
    struct Task {
        std::function<void()> invoke;
        Clock::time_point queued;
    };
    Task take(std::size_t worker);
    void run(std::size_t index);
    static thread_local const ThreadPool *current_;
    static thread_local std::size_t worker_;
    mutable std::mutex mutex_;
    std::condition_variable ready_;
    const SchedulerType scheduler_;
    const std::size_t capacity_;
    const bool timing_;
    std::vector<std::deque<Task>> queues_;
    std::size_t rejected_ = 0, peak_ = 0;
    Clock::duration idle_{}, busy_{}, latency_{};
    std::size_t next_ = 0, pending_ = 0, steals_ = 0, misses_ = 0;
    bool closing_ = false;
    std::once_flag joined_;
    std::size_t submitted_ = 0, completed_ = 0;
    std::vector<std::size_t> counts_;
    std::vector<std::thread> threads_;
};
} // namespace coreexec
