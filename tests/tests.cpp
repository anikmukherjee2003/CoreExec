#include "coreexec/coreexec.hpp"
#include <atomic>
#include <iostream>
#include <numeric>
#include <stdexcept>

namespace {
using namespace coreexec;
#define CHECK(expr)                                                                                \
    do {                                                                                           \
        if (!(expr))                                                                               \
            throw std::runtime_error(#expr);                                                       \
    } while (false)

template <class E, class F> void throws(F fn) {
    try {
        fn();
    } catch (const E &) {
        return;
    }
    throw std::runtime_error("expected exception");
}

void lifecycle() {
    throws<std::invalid_argument>([] { ThreadPool pool(0); });
    ThreadPool pool(3);
    CHECK(pool.size() == 3);
    CHECK(pool.submit([](std::unique_ptr<int> p) { return *p; }, std::make_unique<int>(42)).get() ==
          42);
    int x = 0;
    pool.submit([](int &n) { ++n; }, std::ref(x)).get();
    CHECK(x == 1);
    auto bad = pool.submit([] { throw std::domain_error("task"); });
    throws<std::domain_error>([&] { bad.get(); });
    throws<std::logic_error>([&] { pool.submit([&] { pool.shutdown(); }).get(); });
    throws<std::logic_error>(
        [&] { pool.submit([&] { parallel_for(pool, 0, 1, 1, [](auto) {}); }).get(); });
    auto nested = pool.submit([&] { return pool.submit([] { return 7; }); }).get();
    CHECK(nested.get() == 7);
    pool.shutdown();
    pool.shutdown();
    auto s = pool.statistics();
    CHECK(s.submitted == 7 && s.completed == 7 && !s.queued && !s.active);
    CHECK(std::accumulate(s.per_worker.begin(), s.per_worker.end(), std::size_t{}) == 7);
    throws<std::runtime_error>([&] { pool.submit([] {}); });
    std::atomic<int> done{0};
    for (int i = 0; i < 40; ++i) {
        ThreadPool temporary(2);
        for (int j = 0; j < 20; ++j)
            temporary.submit([&] { ++done; });
    }
    CHECK(done == 800);
}

void worker_exit() {
    struct Cleanup {
        ThreadPool &pool;
        bool &rejected;
        ~Cleanup() {
            try {
                pool.shutdown();
            } catch (const std::logic_error &) {
                rejected = true;
            }
        }
    };
    bool rejected = false;
    ThreadPool pool(1);
    pool.submit([&] { thread_local Cleanup cleanup{pool, rejected}; }).get();
    pool.shutdown();
    CHECK(rejected);
}

void algorithms() {
    ThreadPool pool(4);
    // A callback may modify its argument, but never the loop cursor.
    int visits = 0;
    parallel_for(pool, 0, 8, 8, [&](auto &i) {
        ++visits;
        ++i;
    });
    CHECK(visits == 8);
    CHECK(parallel_reduce(pool, 0, 8, 3, 0, [](auto &i) { return int(i++); }) == 28);
    CHECK(parallel_reduce(pool, SIZE_MAX - 5, SIZE_MAX, 3, 0, [](auto) { return 1; }) == 5);
    throws<std::logic_error>([&] { pool.submit([&] { return sum(pool, {}, 1); }).get(); });
    std::vector<int> v(103);
    parallel_for(pool, 3, v.size(), 7, [&](auto i) { v[i] = static_cast<int>(i); });
    for (std::size_t i = 0; i < v.size(); ++i)
        CHECK(v[i] == (i < 3 ? 0 : static_cast<int>(i)));
    CHECK(parallel_reduce(pool, 0, 103, 9, 11, [&](auto i) { return v[i]; }) ==
          11 + 102 * 103 / 2 - 3);
    CHECK(parallel_reduce(pool, 0, 0, 9, 11, [](auto) { return 0; }) == 11);
    CHECK(parallel_reduce(
              pool, 1, 5, 3, 2, [](auto i) { return int(i); }, std::multiplies<>{}) == 48);
    throws<std::invalid_argument>([&] { parallel_for(pool, 0, 1, 0, [](auto) {}); });
    throws<std::invalid_argument>([&] { parallel_for(pool, 1, 0, 1, [](auto) {}); });
    std::atomic<int> done{0};
    throws<std::domain_error>([&] {
        parallel_for(pool, 0, 50, 1, [&](auto i) {
            if (!i)
                throw std::domain_error("chunk");
            ++done;
        });
    });
    CHECK(done == 49);
    done = 0;
    throws<std::domain_error>([&] {
        parallel_reduce(
            pool, 0, 50, 1, 0, [&](auto) { return ++done; },
            [](int, int) -> int { throw std::domain_error("merge"); });
    });
    CHECK(done == 50);
    CHECK(sum(pool, {}, 4) == 0);
    Array a{INT32_MAX, INT32_MAX, -1};
    CHECK(sum(pool, a, 10) == 4294967293LL && sum(a) == sum(pool, a, 2));
    for (bool padded : {false, true})
        CHECK(count_updates(pool, 107, padded) == 428);
}

void products() {
    ThreadPool pool(3);
    auto a = generate_matrix(7, 5, 1), b = generate_matrix(5, 9, 2);
    Matrix out(7, 9);
    for (auto *executor : {static_cast<ThreadPool *>(nullptr), &pool})
        for (auto tile : {0, 1, 3, 12}) {
            for (std::size_t i = 0; i < out.rows(); ++i)
                std::fill_n(out[i], out.cols(), 9999.0);
            multiply(a, b, out, executor, tile, 2);
            for (int i = 0; i < 7; ++i)
                for (int j = 0; j < 9; ++j) {
                    double expected = 0;
                    for (int k = 0; k < 5; ++k)
                        expected += a[i][k] * b[k][j];
                    CHECK(out[i][j] == expected);
                }
        }
    Matrix one(1, 1);
    one[0][0] = 3;
    Matrix result(1, 1);
    multiply(one, one, result, &pool, 8);
    CHECK(result[0][0] == 9);
    auto moved = std::move(result);
    CHECK(moved[0][0] == 9);
    throws<std::invalid_argument>([&] { multiply(one, one, result); });
    throws<std::invalid_argument>([&] { multiply(one, one, one); });
    throws<std::invalid_argument>([&] { multiply(b, a, out); });
    throws<std::invalid_argument>([&] { multiply(a, b, out, &pool, 1, 0); });
    throws<std::invalid_argument>([] { Matrix bad(0, 3); });
    throws<std::invalid_argument>([] { Matrix bad(SIZE_MAX, 2); });
}

void capacity(SchedulerType scheduler) {
    std::promise<void> started, release;
    auto gate = release.get_future();
    ThreadPool pool(1, scheduler, 1, true);
    auto active = pool.submit([&] {
        started.set_value();
        gate.wait();
        throws<QueueFull>([&] { pool.submit([] {}); });
    });
    started.get_future().wait();
    auto queued = pool.submit([] { return 17; });
    throws<QueueFull>([&] { pool.submit([] {}); });
    release.set_value();
    active.get();
    CHECK(queued.get() == 17);
    pool.submit([] {}).get();
    pool.shutdown();
    throws<std::runtime_error>([&] { pool.submit([] {}); });
    auto s = pool.statistics();
    CHECK(s.peak_queued == 1 && s.rejected == 3 && s.completed == 3 && s.submitted == 3);
    CHECK(s.busy_time.count() > 0 && s.scheduling_latency.count() > 0);

    // Hold the only consumer so the capacity boundary is deterministic.
    std::promise<void> occupied, unblock;
    auto wait = unblock.get_future();
    ThreadPool limited(1, scheduler, 7);
    limited.submit([&] {
        occupied.set_value();
        wait.wait();
    });
    occupied.get_future().wait();
    std::atomic<int> ran{0};
    std::vector<std::thread> senders;
    for (int j = 0; j < 4; ++j)
        senders.emplace_back([&] {
            for (int i = 0; i < 100; ++i) {
                try {
                    limited.submit([&] { ++ran; });
                } catch (const QueueFull &) {
                }
            }
        });
    for (auto &thread : senders)
        thread.join();
    auto saturated = limited.statistics();
    unblock.set_value();
    limited.shutdown();
    CHECK(saturated.queued == 7 && saturated.rejected == 393 && ran == 7);
    CHECK(limited.statistics().busy_time.count() == 0);
}

void local_order(SchedulerType scheduler) {
    std::vector<int> order;
    ThreadPool pool(1, scheduler);
    pool.submit([&] {
            for (int i = 0; i < 4; ++i)
                pool.submit([&, i] { order.push_back(i); });
        })
        .get();
    pool.shutdown();
    if (scheduler == SchedulerType::WorkStealing)
        std::reverse(order.begin(), order.end());
    CHECK(order == std::vector<int>({0, 1, 2, 3}));
}

void drain() {
    std::promise<void> started, release;
    auto gate = release.get_future();
    ThreadPool pool(1);
    auto active = pool.submit([&] {
        started.set_value();
        gate.wait();
    });
    started.get_future().wait();
    auto queued = pool.submit([] { return 42; });
    auto s = pool.statistics();
    std::thread closer([&] { pool.shutdown(); });
    release.set_value();
    pool.shutdown();
    closer.join();
    active.get();
    CHECK(s.active == 1 && s.queued == 1 && s.submitted == 2 && !s.completed);
    CHECK(queued.get() == 42 && pool.statistics().completed == 2);
}

void stealing() {
    ThreadPool pool(4, SchedulerType::WorkStealing);
    std::promise<void> release, stolen;
    auto gate = release.get_future();
    auto observed = stolen.get_future();
    auto parent = pool.submit([&] {
        pool.submit([&] { stolen.set_value(); });
        gate.wait();
    });
    observed.wait();
    release.set_value();
    parent.get();
    CHECK(pool.statistics().steals >= 1);
    throws<std::domain_error>(
        [&] { pool.submit([] { throw std::domain_error("stolen"); }).get(); });
    constexpr int n = 20000;
    std::vector<std::atomic<int>> seen(n);
    for (auto &value : seen)
        value.store(0);
    std::vector<std::thread> producers;
    for (int i = 0; i < 4; ++i)
        producers.emplace_back([&, i] {
            for (int j = i; j < n; j += 4)
                pool.submit([&, j] { ++seen[j]; });
        });
    for (auto &t : producers)
        t.join();
    std::thread closer([&] { pool.shutdown(); });
    pool.shutdown();
    closer.join();
    for (auto &value : seen)
        CHECK(value == 1);
    CHECK(pool.statistics().completed == n + 3);
}

void shutdown_with_children(SchedulerType scheduler) {
    constexpr int n = 128;
    std::promise<void> owner_ready, allow_children, queued, drain_queue, release_owner;
    auto start = allow_children.get_future();
    auto drain = drain_queue.get_future();
    auto finish = release_owner.get_future();
    std::vector<std::future<int>> children(n);
    std::atomic<int> sequence{0};
    ThreadPool pool(2, scheduler, n);

    auto owner = pool.submit([&] {
        owner_ready.set_value();
        start.wait();
        for (int i = 0; i < n; ++i)
            children[i] = pool.submit([&] { return sequence++; });
        queued.set_value();
        finish.wait();
        throws<std::runtime_error>([&] { pool.submit([] {}); });
    });
    owner_ready.get_future().wait();
    auto peer = pool.submit([&] {
        allow_children.set_value();
        drain.wait();
    });
    queued.get_future().wait();
    auto before = pool.statistics();
    auto close = [&] { pool.shutdown(); };
    auto first = std::async(std::launch::async, close);
    auto second = std::async(std::launch::async, close);

    // Before closure the queue is full. After closure rejection must take
    // precedence over capacity, with all previously accepted children intact.
    std::size_t full = 0;
    for (;;) {
        try {
            pool.submit([] {});
        } catch (const QueueFull &) {
            ++full;
            std::this_thread::yield();
        } catch (const std::runtime_error &) {
            break;
        }
    }
    drain_queue.set_value();
    peer.get();
    // Keep the owner occupied. Only the peer can take these children.
    bool ordered = true;
    for (int i = 0; i < n; ++i)
        if (children[i].get() != i)
            ordered = false;
    release_owner.set_value();
    owner.get();
    first.get();
    second.get();
    auto after = pool.statistics();
    CHECK(before.active == 2 && before.queued == n);
    CHECK(ordered && sequence == n && after.completed == n + 2 && after.submitted == n + 2);
    CHECK(after.rejected == full + 2 && !after.active && !after.queued);
    CHECK(after.steals - before.steals == (scheduler == SchedulerType::FIFO ? 0u : n));
}

void stress() {
    shutdown_with_children(SchedulerType::FIFO);
    shutdown_with_children(SchedulerType::WorkStealing);
    stealing();
    drain();
    ThreadPool pool(6);
    std::atomic<int> count{0};
    std::vector<std::thread> producers;
    for (int i = 0; i < 8; ++i)
        producers.emplace_back([&] {
            for (int j = 0; j < 5000; ++j)
                pool.submit([&] { ++count; });
        });
    for (auto &p : producers)
        p.join();
    pool.shutdown();
    CHECK(count == 40000 && pool.statistics().completed == 40000);

    for (int i = 0; i < 30; ++i) {
        ThreadPool racing(3, i % 2 ? SchedulerType::FIFO : SchedulerType::WorkStealing);
        std::atomic<int> accepted{0}, ran{0};
        std::promise<void> start;
        auto gate = start.get_future().share();
        std::thread submitter([&] {
            gate.wait();
            for (int j = 0; j < 1000; ++j) {
                try {
                    racing.submit([&] { ++ran; });
                    ++accepted;
                } catch (const std::runtime_error &) {
                    break;
                }
            }
        });
        std::thread closer([&] {
            gate.wait();
            racing.shutdown();
        });
        start.set_value();
        racing.shutdown();
        closer.join();
        submitter.join();
        CHECK(accepted == ran &&
              racing.statistics().completed == static_cast<std::size_t>(ran.load()));
    }
}
} // namespace
int main(int argc, char **) {
    try {
        if (argc > 1)
            stress();
        else {
            lifecycle();
            worker_exit();
            capacity(SchedulerType::FIFO);
            capacity(SchedulerType::WorkStealing);
            local_order(SchedulerType::FIFO);
            local_order(SchedulerType::WorkStealing);
            algorithms();
            products();
        }
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
