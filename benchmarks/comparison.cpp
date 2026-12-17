#include "coreexec/coreexec.hpp"
#include "measure.hpp"
#include "suite.hpp"
#include <atomic>
#include <iomanip>
#include <iostream>
#include <sstream>

namespace bench {
namespace {
using namespace coreexec;

struct Comparison {
    const Config &cfg;
    std::ostringstream csv;
    std::string host = environment();
    Size block = 0;

    explicit Comparison(const Config &c) : cfg(c) {
        // CSV escapes embedded double quotes by doubling them.
        for (Size pos = 0; (pos = host.find('"', pos)) != std::string::npos; pos += 2)
            host.insert(pos, 1, '"');
        csv << "workload,size,grain,tile,threads,scheduler,timing,repeat,warmup,serial_ms,median_"
               "ms,mad_ms,speedup,efficiency,tasks_s,latency_ns,utilization,steals,failed_steals,"
               "peak_queued,per_worker,environment\n";
        std::cout << environment() << '\n';
    }

    template <class Run, class Check>
    void study(const std::string &name, Size size, Size grain, Size tile, Run run, Check check) {
        auto time = [&](ThreadPool *pool) {
            return measure(
                cfg.warmup, cfg.repeat,
                [&] {
                    run(pool);
                    return true;
                },
                [&](bool) { return check(); });
        };
        auto serial = time(nullptr);
        for (auto workers : cfg.threads) {
            // A balanced Latin square rotates position and immediate predecessor.
            // Only one pool is live, so idle variants cannot consume worker slots.
            constexpr Size order[4][4] = {{0, 1, 3, 2}, {1, 2, 0, 3}, {2, 3, 1, 0}, {3, 0, 2, 1}};
            for (auto variant : order[block++ % 4]) {
                const auto kind = variant < 2 ? SchedulerType::FIFO : SchedulerType::WorkStealing;
                const bool timing = variant % 2;
                if (!cfg.compare && (!timing || kind != cfg.scheduler))
                    continue;
                ThreadPool pool(workers, kind, 0, timing);
                using Clock = std::chrono::steady_clock;
                const auto start = Clock::now();
                auto t = time(&pool);
                pool.shutdown();
                const auto interval =
                    std::chrono::duration<double, std::nano>(Clock::now() - start).count();
                auto s = pool.statistics();
                auto trials = cfg.repeat + cfg.warmup;
                const auto tasks = (name == "matrix" || name == "reduction")
                                       ? 1 + (size - 1) / grain
                                       : size + (name == "irregular");
                if (s.completed != tasks * trials || s.submitted != s.completed || s.rejected ||
                    s.active || s.queued)
                    throw std::runtime_error("invalid scheduler accounting");
                const auto speedup = serial.median_ms / t.median_ms;
                csv << std::setprecision(10) << name << ',' << size << ',' << grain << ',' << tile
                    << ',' << workers << ',' << scheduler_name(kind) << ',' << timing << ','
                    << cfg.repeat << ',' << cfg.warmup << ',' << serial.median_ms << ','
                    << t.median_ms << ',' << t.mad_ms << ',' << speedup << ',' << speedup / workers
                    << ',' << (s.completed / trials) * 1000.0 / t.median_ms << ',';
                if (timing)
                    csv << double(s.scheduling_latency.count()) / s.completed;
                csv << ',';
                if (timing)
                    csv << s.busy_time.count() / (workers * interval);
                csv << ',' << s.steals << ',' << s.failed_steals << ',' << s.peak_queued << ',';
                for (Size i = 0; i < workers; ++i)
                    csv << (i ? " " : "") << s.per_worker[i];
                csv << ",\"" << host << "\"\n";
                std::cout << name << " size=" << size << " tile=" << tile << " "
                          << scheduler_name(kind) << " workers=" << workers << " timing=" << timing
                          << " median=" << t.median_ms << " ms MAD=" << t.mad_ms
                          << " ms speedup=" << speedup << " steals=" << s.steals << '\n';
            }
        }
    }
};

using Word = std::uint64_t;
Word compute(Word x, Size steps) {
    // Unsigned wraparound and a loop-carried dependency keep work deterministic.
    for (Size j = 0; j < steps; ++j) {
        x ^= x >> 27;
        x *= 0x2545f4914f6cdd1dULL;
        x ^= x << 13;
    }
    return x;
}

enum class Placement { Direct, Local, Producers };

void batch(Comparison &report, const std::string &name, Size n, Size steps, Placement placement) {
    std::vector<Word> output(n), expected(n);
    std::vector<std::future<void>> futures(n);
    auto work = [&](Size i) {
        auto cost = placement == Placement::Local && i % 17 == 0 ? steps * 16 : steps;
        return compute(i + 1, cost);
    };
    for (Size i = 0; i < n; ++i)
        expected[i] = work(i);
    auto run = [&](ThreadPool *pool) {
        if (!pool) {
            for (Size i = 0; i < n; ++i)
                output[i] = work(i);
            return;
        }
        auto submit = [&](Size first, Size stride) {
            for (Size i = first; i < n; i += stride)
                futures[i] = pool->submit([&, i] { output[i] = work(i); });
        };
        if (placement == Placement::Local) {
            // Only the caller waits. All children initially share one owner's deque.
            pool->submit(submit, 0, 1).get();
        } else if (placement == Placement::Producers) {
            std::vector<std::future<void>> producers;
            producers.reserve(4);
            // Destroy the promise before joining if a launch fails. Waiting
            // producers then get broken_promise instead of blocking unwinding.
            std::promise<void> start;
            auto gate = start.get_future().share();
            for (Size i = 0; i < 4; ++i)
                producers.push_back(std::async(std::launch::async, [submit, gate, i] {
                    gate.get();
                    submit(i, 4);
                }));
            start.set_value();
            for (auto &f : producers)
                f.get();
        } else
            submit(0, 1);
        for (auto &f : futures)
            f.get();
    };
    report.study(name, n, steps, 0, run, [&] {
        bool valid = output == expected;
        std::fill(output.begin(), output.end(), 0);
        return valid;
    });
}

void graph(Comparison &report, const std::string &shape, Size n, Size steps) {
    TaskGraph dag;
    std::vector<std::vector<Size>> inputs(n);
    std::vector<Word> output(n), expected(n);
    std::vector<std::atomic<bool>> complete(n);
    std::vector<TaskResult> results;
    auto value = [&](Size i, const std::vector<Word> &data) {
        Word seed = i + 1;
        for (auto parent : inputs[i])
            seed = seed * 31 + data[parent];
        return compute(seed, steps);
    };
    auto execute = [&](Size i) {
        for (auto parent : inputs[i])
            if (!complete[parent].load(std::memory_order_acquire))
                throw std::logic_error("early graph task");
        output[i] = value(i, output);
        complete[i].store(true, std::memory_order_release);
    };
    for (Size i = 0; i < n; ++i) {
        complete[i].store(false);
        if (shape == "chain" && i)
            inputs[i].push_back(i - 1);
        if (shape == "fork_join" && i) {
            if (i + 1 == n) {
                for (Size j = 1; j < i; ++j)
                    inputs[i].push_back(j);
            } else
                inputs[i].push_back(0);
        }
        if (shape == "staged" && i >= 8)
            inputs[i] = {i - 8, (i / 8 - 1) * 8 + (i + 1) % 8};
        expected[i] = value(i, expected);
        dag.add([&, i] { execute(i); });
        for (auto parent : inputs[i])
            dag.precede(parent, i);
    }
    auto run = [&](ThreadPool *pool) {
        if (pool) {
            results = dag.run(*pool);
            if (results.size() != n)
                throw std::runtime_error("missing graph results");
        } else
            for (Size i = 0; i < n; ++i)
                execute(i);
    };
    report.study(shape, n, steps, 0, run, [&] {
        bool valid = output == expected;
        for (Size i = 0; i < n; ++i) {
            valid = valid && complete[i].load() &&
                    (results.empty() || results[i].status == TaskStatus::Succeeded);
            complete[i].store(false);
        }
        results.clear();
        std::fill(output.begin(), output.end(), 0);
        return valid;
    });
}

void kernels(Comparison &report, Size n) {
    const auto a = generate_matrix(n, n, 42), b = generate_matrix(n, n, 17);
    Matrix out(n, n), expected(n, n);
    multiply(a, b, expected);
    std::fill_n(out[0], n * n, 1e9);
    auto matrix = [&](Size tile) {
        report.study(
            "matrix", n, 8, tile, [&](ThreadPool *pool) { multiply(a, b, out, pool, tile, 8); },
            [&] {
                bool valid = out.values() == expected.values();
                std::fill_n(out[0], n * n, 1e9);
                return valid;
            });
    };
    matrix(0);
    for (auto tile : report.cfg.tiles)
        matrix(tile);
    Array data(n * 4096);
    std::int64_t answer = 0, result = 0;
    for (Size i = 0; i < data.size(); ++i) {
        data[i] = int(i % 101) - 49;
        answer += data[i];
    }
    report.study(
        "reduction", data.size(), 16384, 0,
        [&](ThreadPool *pool) { result = pool ? sum(*pool, data, 16384) : serial_sum(data); },
        [&] { return result == answer; });
}
} // namespace

void compare(const Config &cfg) {
    Comparison report(cfg);
    const auto steps = cfg.chunk ? cfg.chunk : 1024;
    auto sizes = cfg.sizes;
    if (sizes.empty())
        sizes.push_back(128);
    for (auto n : sizes) {
        if (n < 3 || n > (cfg.compare ? 1024u : 100000u) || steps > 1000000)
            throw std::invalid_argument(
                "expected size 3..1024 for comparison or 3..100000 standalone, chunk <= 1000000");
        if (cfg.compare) {
            kernels(report, n);
            batch(report, "tiny", n, 1, Placement::Direct);
            batch(report, "uniform", n, steps, Placement::Direct);
            batch(report, "large", n, steps * 32, Placement::Direct);
            batch(report, "producers", n, steps, Placement::Producers);
        }
        if (cfg.compare || cfg.command == "irregular")
            batch(report, "irregular", n, steps, Placement::Local);
        if (cfg.compare || cfg.command == "task-graph")
            for (auto shape : {"chain", "fork_join", "wide", "staged"})
                graph(report, shape, n, steps);
    }
    save(cfg, report.csv.str());
}
} // namespace bench
