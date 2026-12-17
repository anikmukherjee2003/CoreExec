#include "coreexec/task_graph.hpp"
#include <algorithm>

namespace coreexec {
std::unique_lock<std::mutex> TaskGraph::exclusive() {
    std::unique_lock lock(gate_, std::try_to_lock);
    if (!lock)
        throw std::logic_error("graph in use");
    return lock;
}

TaskGraph::Id TaskGraph::append(std::function<std::any()> fn) {
    auto guard = exclusive();
    nodes_.push_back({std::move(fn), {}, 0});
    return nodes_.size() - 1;
}

void TaskGraph::precede(Id before, Id after) {
    auto guard = exclusive();
    auto &out = nodes_.at(before).successors;
    auto &target = nodes_.at(after);
    if (std::find(out.begin(), out.end(), after) != out.end())
        throw std::invalid_argument("duplicate edge");
    out.push_back(after);
    ++target.inputs;
}

std::vector<TaskResult> TaskGraph::run(ThreadPool &pool) {
    if (pool.is_worker())
        throw std::logic_error("graph cannot wait on its own pool");
    auto guard = exclusive();
    const auto n = nodes_.size();
    std::vector<std::size_t> remaining(n);
    std::vector<Id> ready;
    ready.reserve(n);
    for (Id i = 0; i < n; ++i) {
        remaining[i] = nodes_[i].inputs;
        if (!remaining[i])
            ready.push_back(i);
    }
    // Kahn's algorithm must visit even disconnected components before we submit anything.
    const auto roots = ready.size();
    for (Id i = 0; i < ready.size(); ++i)
        for (auto child : nodes_[ready[i]].successors)
            if (!--remaining[child])
                ready.push_back(child);
    if (ready.size() != n)
        throw std::invalid_argument("cycle in task graph");
    ready.resize(roots);
    for (Id i = 0; i < n; ++i)
        remaining[i] = nodes_[i].inputs;

    // Reserve all bookkeeping before any worker borrows this frame.
    std::vector<TaskResult> results(n);
    std::vector<Id> done;
    done.reserve(n);
    std::mutex mutex;
    std::condition_variable changed;
    auto finish = [&](Id id) {
        std::lock_guard lock(mutex);
        done.push_back(id);
        changed.notify_one();
    };

    for (std::size_t processed = 0; processed < n; ++processed) {
        while (!ready.empty()) {
            const auto id = ready.back();
            ready.pop_back();
            if (results[id].status == TaskStatus::Skipped) {
                finish(id);
                continue;
            }
            try {
                pool.submit([&, id] {
                    try {
                        results[id].value = nodes_[id].invoke();
                    } catch (...) {
                        results[id].status = TaskStatus::Failed;
                        results[id].error = std::current_exception();
                    }
                    finish(id);
                });
            } catch (...) {
                // Capacity, closure and submission errors are terminal for this node.
                results[id].status = TaskStatus::Failed;
                results[id].error = std::current_exception();
                finish(id);
            }
        }
        std::unique_lock lock(mutex);
        changed.wait(lock, [&] { return !done.empty(); });
        auto id = done.back();
        done.pop_back();
        lock.unlock();
        for (auto child : nodes_[id].successors) {
            if (results[id].status != TaskStatus::Succeeded)
                results[child].status = TaskStatus::Skipped;
            if (!--remaining[child])
                ready.push_back(child);
        }
    }
    return results;
}
} // namespace coreexec
