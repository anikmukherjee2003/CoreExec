#pragma once
#include <condition_variable>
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
    std::size_t submitted, queued, active, completed;
    std::vector<std::size_t> per_worker;
};

class ThreadPool {
  public:
    explicit ThreadPool(std::size_t workers);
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
    void run(std::size_t index);
    static thread_local const ThreadPool *current_;
    mutable std::mutex mutex_;
    std::condition_variable ready_;
    std::queue<std::function<void()>> queue_;
    bool closing_ = false;
    std::once_flag joined_;
    std::size_t submitted_ = 0, completed_ = 0;
    std::vector<std::size_t> counts_;
    std::vector<std::thread> threads_;
};
} // namespace coreexec
