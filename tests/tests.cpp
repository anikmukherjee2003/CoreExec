#include "coreexec/coreexec.hpp"
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <functional>
#include <future>
#include <iostream>
#include <memory>
#include <numeric>
#include <stdexcept>
#include <thread>
#include <utility>
#include <vector>

using namespace std;

namespace {
using namespace coreexec;

#define CHECK(expr)                                                                                \
    do {                                                                                           \
        if (!(expr)) {                                                                             \
            throw runtime_error(#expr);                                                            \
        }                                                                                          \
    } while (false)

template <class E, class F>
void throws(F fn) {
    try {
        fn();
    } catch (const E &) {
        return;
    }
    throw runtime_error("expected exception");
}

void lifecycle() {
    throws<invalid_argument>([] { ThreadPool pool(0); });
    ThreadPool pool(3);
    CHECK(pool.size() == 3);
    CHECK(pool.submit([](unique_ptr<int> p) { return *p; }, make_unique<int>(42)).get() == 42);
    int x = 0;
    pool.submit([](int &n) { ++n; }, ref(x)).get();
    CHECK(x == 1);
    auto failed_task = pool.submit([] { throw domain_error("task"); });
    throws<domain_error>([&] { failed_task.get(); });
    throws<logic_error>([&] { pool.submit([&] { pool.shutdown(); }).get(); });
    throws<logic_error>(
        [&] { pool.submit([&] { parallel_for(pool, 0, 1, 1, [](auto) {}); }).get(); });
    auto nested = pool.submit([&] { return pool.submit([] { return 7; }); }).get();
    CHECK(nested.get() == 7);
    pool.shutdown();
    pool.shutdown();
    const auto stats = pool.statistics();
    CHECK(stats.submitted == 7 && stats.completed == 7 && !stats.queued && !stats.active);
    CHECK(accumulate(stats.per_worker.begin(), stats.per_worker.end(), size_t{}) == 7);
    throws<runtime_error>([&] { pool.submit([] {}); });
    atomic<int> done{0};
    for (int i = 0; i < 40; ++i) {
        ThreadPool temporary(2);
        for (int j = 0; j < 20; ++j) {
            temporary.submit([&] { ++done; });
        }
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
            } catch (const logic_error &) {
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
    throws<logic_error>([&] { pool.submit([&] { return sum(pool, {}, 1); }).get(); });
    vector<int> v(103);
    parallel_for(pool, 3, v.size(), 7, [&](auto i) { v[i] = static_cast<int>(i); });
    for (size_t i = 0; i < v.size(); ++i) {
        CHECK(v[i] == (i < 3 ? 0 : static_cast<int>(i)));
    }
    CHECK(parallel_reduce(pool, 0, 103, 9, 11, [&](auto i) { return v[i]; }) ==
          11 + 102 * 103 / 2 - 3);
    CHECK(parallel_reduce(pool, 0, 0, 9, 11, [](auto) { return 0; }) == 11);
    CHECK(parallel_reduce(pool, 1, 5, 3, 2, [](auto i) { return int(i); }, multiplies<>{}) == 48);
    throws<invalid_argument>([&] { parallel_for(pool, 0, 1, 0, [](auto) {}); });
    throws<invalid_argument>([&] { parallel_for(pool, 1, 0, 1, [](auto) {}); });
    atomic<int> done{0};
    throws<domain_error>([&] {
        parallel_for(pool, 0, 50, 1, [&](auto i) {
            if (!i) {
                throw domain_error("chunk");
            }
            ++done;
        });
    });
    CHECK(done == 49);
    done = 0;
    throws<domain_error>([&] {
        parallel_reduce(
            pool, 0, 50, 1, 0, [&](auto) { return ++done; },
            [](int, int) -> int { throw domain_error("merge"); });
    });
    CHECK(done == 50);
    CHECK(sum(pool, {}, 4) == 0);
    Array a{INT32_MAX, INT32_MAX, -1};
    CHECK(sum(pool, a, 10) == 4294967293LL && sum(a) == sum(pool, a, 2));
    for (bool padded : {false, true}) {
        CHECK(count_updates(pool, 107, padded) == 428);
    }
}

void products() {
    ThreadPool pool(3);
    auto a = generate_matrix(7, 5, 1), b = generate_matrix(5, 9, 2);
    Matrix out(7, 9);
    for (auto *executor : {static_cast<ThreadPool *>(nullptr), &pool}) {
        for (auto tile : {0, 1, 3, 12}) {
            for (size_t i = 0; i < out.rows(); ++i) {
                fill_n(out[i], out.cols(), 9999.0);
            }
            multiply(a, b, out, executor, tile, 2);
            for (int i = 0; i < 7; ++i) {
                for (int j = 0; j < 9; ++j) {
                    double expected = 0;
                    for (int k = 0; k < 5; ++k) {
                        expected += a[i][k] * b[k][j];
                    }
                    CHECK(out[i][j] == expected);
                }
            }
        }
    }
    Matrix one(1, 1);
    one[0][0] = 3;
    Matrix result(1, 1);
    multiply(one, one, result, &pool, 8);
    CHECK(result[0][0] == 9);
    auto moved = move(result);
    CHECK(moved[0][0] == 9);
    throws<invalid_argument>([&] { multiply(one, one, result); });
    throws<invalid_argument>([&] { multiply(one, one, one); });
    throws<invalid_argument>([&] { multiply(b, a, out); });
    throws<invalid_argument>([&] { multiply(a, b, out, &pool, 1, 0); });
    throws<invalid_argument>([] { Matrix bad(0, 3); });
    throws<invalid_argument>([] { Matrix bad(SIZE_MAX, 2); });
}

void drain() {
    promise<void> started;
    promise<void> release;
    auto gate = release.get_future();
    ThreadPool pool(1);
    auto active = pool.submit([&] {
        started.set_value();
        gate.wait();
    });
    started.get_future().wait();
    auto queued = pool.submit([] { return 42; });
    const auto stats = pool.statistics();
    thread closer([&] { pool.shutdown(); });
    release.set_value();
    pool.shutdown();
    closer.join();
    active.get();
    CHECK(stats.active == 1 && stats.queued == 1 && stats.submitted == 2 && !stats.completed);
    CHECK(queued.get() == 42 && pool.statistics().completed == 2);
}

void stress() {
    drain();
    ThreadPool pool(6);
    atomic<int> count{0};
    vector<thread> producers;
    for (int i = 0; i < 8; ++i) {
        producers.emplace_back([&] {
            for (int j = 0; j < 5000; ++j) {
                pool.submit([&] { ++count; });
            }
        });
    }
    for (auto &p : producers) {
        p.join();
    }
    pool.shutdown();
    CHECK(count == 40000 && pool.statistics().completed == 40000);

    for (int i = 0; i < 30; ++i) {
        ThreadPool racing(3);
        atomic<int> accepted{0};
        atomic<int> ran{0};
        promise<void> start;
        auto gate = start.get_future().share();
        thread submitter([&] {
            gate.wait();
            for (int j = 0; j < 1000; ++j) {
                try {
                    racing.submit([&] { ++ran; });
                    ++accepted;
                } catch (const runtime_error &) {
                    break;
                }
            }
        });
        thread closer([&] {
            gate.wait();
            racing.shutdown();
        });
        start.set_value();
        racing.shutdown();
        closer.join();
        submitter.join();
        CHECK(accepted == ran && racing.statistics().completed == static_cast<size_t>(ran.load()));
    }
}
} // namespace
int main(int argc, char **) {
    try {
        if (argc > 1) {
            stress();
        } else {
            lifecycle();
            worker_exit();
            algorithms();
            products();
        }
    } catch (const exception &e) {
        cerr << e.what() << '\n';
        return 1;
    }
}
