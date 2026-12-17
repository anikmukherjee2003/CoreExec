#include <atomic>
#include <coreexec/coreexec.hpp>

using namespace coreexec;

namespace {
void check(bool valid) {
    if (!valid)
        throw std::runtime_error("graph check failed");
}
template <class E, class F> void expect(F fn) {
    try {
        fn();
    } catch (const E &) {
        return;
    }
    throw std::runtime_error("expected graph error");
}

void graph_reuse(ThreadPool &pool) {
    TaskGraph graph;
    bool fail = true;
    int dependent_calls = 0;
    auto a = graph.add([&] {
        if (fail)
            throw std::runtime_error("root");
        return std::any{42};
    });
    auto b = graph.add([] { return std::any{}; });
    auto join = graph.add([&] { ++dependent_calls; });
    auto leaf = graph.add([&] { return ++dependent_calls; });
    graph.precede(a, join);
    graph.precede(b, join);
    graph.precede(join, leaf);
    for (int i = 0; i < 6; ++i) {
        auto results = graph.run(pool);
        check(!results[b].get<std::any>().has_value());
        if (fail) {
            check(results[a].status == TaskStatus::Failed);
            check(results[join].status == TaskStatus::Skipped);
            expect<std::logic_error>([&] { results[leaf].get<int>(); });
            check(dependent_calls == i);
        } else {
            check(std::any_cast<int>(results[a].get<std::any>()) == 42);
            check(results[join].status == TaskStatus::Succeeded &&
                  !results[join].value.has_value());
            check(results[leaf].get<int>() == i + 1);
        }
        fail = !fail;
    }
}

void graphs(SchedulerType scheduler) {
    ThreadPool pool(3, scheduler);
    graph_reuse(pool);
    TaskGraph graph;
    check(graph.run(pool).empty());
    int a = 0, b = 0, c = 0;
    auto root = graph.add([&] { a = 3; });
    std::promise<void> left, right;
    auto l = left.get_future(), r = right.get_future();
    auto first = graph.add([&] {
        left.set_value();
        r.wait();
        b = a * 2;
    });
    auto second = graph.add([&] {
        right.set_value();
        l.wait();
        c = a * 3;
    });
    auto join = graph.add([&] { return b + c; });
    graph.precede(root, first);
    graph.precede(root, second);
    graph.precede(first, join);
    graph.precede(second, join);
    expect<std::invalid_argument>([&] { graph.precede(first, join); });
    expect<std::out_of_range>([&] { graph.precede(root, 100); });
    auto results = graph.run(pool);
    check(results.at(join).get<int>() == 15);
    expect<std::logic_error>([&] { pool.submit([&] { graph.run(pool); }).get(); });

    TaskGraph bad;
    std::atomic<int> calls{0};
    bad.add([&] { ++calls; });
    auto x = bad.add([] {}), y = bad.add([] {});
    bad.precede(x, y);
    bad.precede(y, x);
    expect<std::invalid_argument>([&] { bad.run(pool); });
    check(!calls);

    TaskGraph failed;
    failed.add([] { throw std::domain_error("failure"); });
    for (int i = 1; i <= 10000; ++i) {
        failed.add([&] { ++calls; });
        failed.precede(i - 1, i);
    }
    failed.add([] { return 19; });
    auto res = failed.run(pool);
    expect<std::domain_error>([&] { res[0].get<int>(); });
    check(!calls && res[10000].status == TaskStatus::Skipped && res.back().get<int>() == 19);

    TaskGraph closing;
    std::promise<void> started, release;
    auto gate = release.get_future();
    closing.add([&] {
        started.set_value();
        gate.wait();
    });
    closing.add([] {});
    closing.add([] {});
    closing.precede(0, 1);
    closing.precede(1, 2);
    auto future = std::async(std::launch::async, [&] { return closing.run(pool); });
    started.get_future().wait();
    expect<std::logic_error>([&] { closing.add([] {}); });
    expect<std::logic_error>([&] { closing.run(pool); });
    auto shutdown = std::async(std::launch::async, [&] { pool.shutdown(); });
    // Observe closure through the public API before releasing the root.
    for (;;) {
        try {
            pool.submit([] {}).get();
        } catch (const std::runtime_error &) {
            break;
        }
    }
    release.set_value();
    auto stopped = future.get();
    shutdown.get();
    check(stopped[0].status == TaskStatus::Succeeded && stopped[1].status == TaskStatus::Failed &&
          stopped[2].status == TaskStatus::Skipped);
    check(closing.run(pool).front().status == TaskStatus::Failed);

    ThreadPool bounded(1, scheduler, 1);
    std::promise<void> unblock, occupied;
    auto wait = unblock.get_future();
    bounded.submit([&] {
        occupied.set_value();
        wait.wait();
    });
    occupied.get_future().wait();
    bounded.submit([] {});
    auto full = closing.run(bounded);
    unblock.set_value();
    bounded.shutdown();
    expect<QueueFull>([&] { full[0].get<int>(); });
    check(full[2].status == TaskStatus::Skipped);
}
} // namespace
int main() {
    graphs(SchedulerType::FIFO);
    graphs(SchedulerType::WorkStealing);
}
