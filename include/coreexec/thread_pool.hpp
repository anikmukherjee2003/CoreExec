#pragma once

#include <condition_variable>
#include <cstddef>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <queue>
#include <thread>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

namespace coreexec {

struct Statistics {
    std::size_t submitted;
    std::size_t queued;
    std::size_t active;
    std::size_t completed;
    std::vector<std::size_t> per_worker;
};

class ThreadPool {
public:
    explicit ThreadPool(std::size_t workers);
    ~ThreadPool();
    ThreadPool(const ThreadPool &) = delete;
    ThreadPool &operator=(const ThreadPool &) = delete;

    template <class F, class... Args>
    auto submit(F &&fn, Args &&...args) {
        using Result = std::invoke_result_t<std::decay_t<F>, std::decay_t<Args>...>;
        using Arguments = std::tuple<std::decay_t<Args>...>;

        auto work = std::make_shared<std::packaged_task<Result()>>(
            [f = std::forward<F>(fn),
             values = Arguments(std::forward<Args>(args)...)]() mutable -> Result {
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
    void run(std::size_t worker_index);

    static thread_local const ThreadPool *current_;

    mutable std::mutex mutex_;
    std::condition_variable ready_;
    std::queue<std::function<void()>> queue_;
    bool closing_ = false;
    std::once_flag joined_;
    std::size_t submitted_ = 0;
    std::size_t completed_ = 0;
    std::vector<std::size_t> counts_;
    std::vector<std::thread> threads_;
};
} // namespace coreexec
