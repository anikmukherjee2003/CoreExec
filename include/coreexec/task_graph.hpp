#pragma once
#include "thread_pool.hpp"
#include <any>

namespace coreexec {
enum class TaskStatus { Succeeded, Failed, Skipped };

struct TaskResult {
    TaskStatus status = TaskStatus::Succeeded;
    std::any value;
    std::exception_ptr error;
    template <class T> T get() const {
        if (error)
            std::rethrow_exception(error);
        if (status == TaskStatus::Skipped)
            throw std::logic_error("prerequisite failed");
        return std::any_cast<T>(value);
    }
};

class TaskGraph {
  public:
    using Id = std::size_t;
    template <class F> Id add(F fn) {
        return append([f = std::move(fn)]() mutable -> std::any {
            if constexpr (std::is_void_v<std::invoke_result_t<F &>>) {
                std::invoke(f);
                return {};
            } else {
                // The converting constructor would unwrap a returned std::any,
                // losing its type (or confusing an empty value with void).
                using Value = std::decay_t<std::invoke_result_t<F &>>;
                return std::any(std::in_place_type<Value>, std::invoke(f));
            }
        });
    }
    void precede(Id before, Id after);
    std::vector<TaskResult> run(ThreadPool &pool);

  private:
    struct Node {
        std::function<std::any()> invoke;
        std::vector<Id> successors;
        std::size_t inputs;
    };
    Id append(std::function<std::any()> fn);
    std::unique_lock<std::mutex> exclusive();
    std::vector<Node> nodes_;
    std::mutex gate_;
};
} // namespace coreexec
