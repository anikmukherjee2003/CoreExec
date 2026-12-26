#include "suite.hpp"
#include "build_flags.hpp"
#include "coreexec/coreexec.hpp"
#include "measure.hpp"
#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <future>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <sys/utsname.h>
#include <thread>

namespace bench {
using namespace coreexec;
using namespace std;

string environment() {
    ifstream cpu("/proc/cpuinfo");
    string line;
    string model = "unknown";
    while (getline(cpu, line)) {
        if (line.rfind("model name", 0) == 0) {
            model = line.substr(line.find(':') + 2);
            break;
        }
    }
    struct utsname os{};
    uname(&os);

    ostringstream out;
    out << model << " | logical CPUs " << thread::hardware_concurrency() << " | " << os.sysname
        << " " << os.release << " " << os.machine << " | "
#ifdef __clang__
        << "Clang "
#else
        << "GCC "
#endif
        << __VERSION__ << " | " << build_flags;
    return out.str();
}

namespace {

struct Report {
    const Config &config;
    ostringstream csv;
    string host = environment();

    explicit Report(const Config &settings) : config(settings) {
        csv << "study,variant,size,rows,inner,cols,threads,tile,chunk,warmup,repeat,median_ms,mad_"
               "ms,speedup,efficiency,tasks_s,ns_task,environment\n";
        cout << host << "\n";
    }

    void row(string study, string variant, Size workload_size, Size workers, Timing timing,
             double baseline_ms = 0, Size tile = 0, Size chunk = 0, Size tasks = 0) {
        const auto speedup = baseline_ms / timing.median_ms;
        csv << setprecision(10) << study << ',' << variant << ',' << workload_size << ',';
        if (study == "matrix") {
            csv << (config.rows ? config.rows : workload_size) << ','
                << (config.inner ? config.inner : workload_size) << ','
                << (config.cols ? config.cols : workload_size);
        } else {
            csv << ",,";
        }
        csv << ',' << workers << ',' << tile << ',' << chunk << ',' << config.warmup << ','
            << config.repeat << ',' << timing.median_ms << ',' << timing.mad_ms << ',';
        if (baseline_ms) {
            csv << speedup;
        }
        csv << ',';
        if (baseline_ms) {
            csv << speedup / workers;
        }
        csv << ',';
        if (tasks) {
            csv << tasks * 1000.0 / timing.median_ms;
        }
        csv << ',';
        if (tasks) {
            csv << timing.median_ms * 1e6 / tasks;
        }
        csv << ",\"";
        for (char ch : host) {
            if (ch == '"') {
                csv << '"';
            }
            csv << ch;
        }
        csv << "\"\n";
        cout << study << " " << variant;
        if (study == "matrix") {
            cout << " shape=" << (config.rows ? config.rows : workload_size) << 'x'
                 << (config.inner ? config.inner : workload_size) << 'x'
                 << (config.cols ? config.cols : workload_size);
        } else {
            cout << " n=" << workload_size;
        }
        cout << " threads=" << workers;
        if (tile) {
            cout << " tile=" << tile;
        }
        cout << " median=" << timing.median_ms << " ms MAD=" << timing.mad_ms << " ms";
        if (baseline_ms) {
            cout << " speedup=" << speedup << " efficiency=" << speedup / workers;
        }
        if (tasks) {
            cout << " tasks/s=" << tasks * 1000.0 / timing.median_ms
                 << " ns/task=" << timing.median_ms * 1e6 / tasks;
        }
        cout << '\n';
    }
};

void matrix(Report &report, Size size) {
    const auto &config = report.config;
    const auto rows = config.rows ? config.rows : size;
    const auto inner = config.inner ? config.inner : size;
    const auto cols = config.cols ? config.cols : size;
    if (max({rows, inner, cols}) > 8192) {
        throw invalid_argument("CLI matrix dimension exceeds 8192");
    }

    const auto left = generate_matrix(rows, inner, 42);
    const auto right = generate_matrix(inner, cols, 17);
    Matrix reference(rows, cols);
    Matrix output(rows, cols);
    multiply(left, right, reference);
    // Every trial must write every cell. A previous correct product would
    // otherwise hide missing rows or even an entirely skipped kernel.
    auto reset_output = [&] { fill_n(output[0], output.values().size(), 1e9); };
    reset_output();

    auto measure_product = [&](ThreadPool *pool, Size tile, Size grain) {
        return measure(
            config.warmup, config.repeat,
            [&] {
                multiply(left, right, output, pool, tile, grain);
                return &output;
            },
            [&](auto result) {
                const bool valid = result->values() == reference.values();
                reset_output();
                return valid;
            });
    };
    const auto serial = measure_product(nullptr, 0, 1);
    report.row("matrix", "serial", size, 1, serial, serial.median_ms);

    vector<double> blocked_baselines;
    for (auto tile : config.tiles) {
        const auto timing = measure_product(nullptr, tile, 1);
        blocked_baselines.push_back(timing.median_ms);
        report.row("matrix", "blocked", size, 1, timing, timing.median_ms, tile);
    }
    for (auto workers : config.threads) {
        ThreadPool pool(workers);
        const auto grain = config.chunk ? config.chunk : 1 + (rows - 1) / workers;
        report.row("matrix", "parallel", size, workers, measure_product(&pool, 0, grain),
                   serial.median_ms, 0, grain);
        for (Size i = 0; i < config.tiles.size(); ++i) {
            report.row("matrix", "parallel_blocked", size, workers,
                       measure_product(&pool, config.tiles[i], grain), blocked_baselines[i],
                       config.tiles[i], grain);
        }
    }
}

void reduction(Report &report, Size size) {
    if (size > 100000000) {
        throw invalid_argument("maximum 100000000 elements");
    }
    Array data(size);
    for (Size i = 0; i < size; ++i) {
        data[i] = static_cast<int>(i % 101) - 49;
    }

    // Each complete period sums to 101. Validate both kernels independently.
    const int64_t tail = size % 101;
    const int64_t expected = static_cast<int64_t>(size - size % 101) + tail * (tail - 99) / 2;
    auto check = [&](auto value) { return value == expected; };
    const auto &config = report.config;
    auto serial = measure(
        config.warmup, config.repeat,
        [&] {
#if defined(__GNUC__) || defined(__clang__)
            // Prevent whole-program optimizers from reusing a prior sum.
            __asm__ __volatile__("" : : "r"(data.data()) : "memory");
#endif
            return sum(data);
        },
        check);
    report.row("reduction", "serial", size, 1, serial, serial.median_ms);
    for (auto workers : config.threads) {
        ThreadPool pool(workers);
        const auto grain = config.chunk ? config.chunk : 1 + (size - 1) / (4 * workers);
        const auto timing =
            measure(config.warmup, config.repeat, [&] { return sum(pool, data, grain); }, check);
        report.row("reduction", "parallel", size, workers, timing, serial.median_ms, 0, grain);
    }
}

void counters(Report &report, Size iterations) {
    for (auto workers : report.config.threads) {
        ThreadPool pool(workers);
        for (bool separated : {false, true}) {
            const auto timing = measure(
                report.config.warmup, report.config.repeat,
                [&] { return count_updates(pool, iterations, separated); },
                [&](auto value) { return value == uint64_t{iterations} * workers; });
            report.row("false-sharing", separated ? "separated" : "adjacent", iterations, workers,
                       timing);
        }
    }
}

void scheduling(Report &report, Size task_count) {
    if (task_count > 1000000) {
        throw invalid_argument("maximum 1000000 scheduling tasks");
    }
    for (auto workers : report.config.threads) {
        ThreadPool pool(workers);
        vector<future<int>> results;
        results.reserve(task_count);
        const auto timing = measure(
            report.config.warmup, report.config.repeat,
            [&] {
                results.clear();
                for (Size i = 0; i < task_count; ++i) {
                    results.push_back(pool.submit([] { return 1; }));
                }

                Size total = 0;
                for (auto &result : results) {
                    total += result.get();
                }
                return total;
            },
            [&](auto total) { return total == task_count; });
        report.row("scheduling", "batch", task_count, workers, timing, 0, 0, 1, task_count);
    }
}
} // namespace

void run(const Config &config) {
    Report report(config);
    auto study = [&](string name, Size default_size, auto run_study) {
        if (config.command != "benchmark" && config.command != name) {
            return;
        }
        if (config.sizes.empty()) {
            run_study(report, default_size);
        } else {
            for (auto size : config.sizes) {
                run_study(report, size);
            }
        }
    };

    study("matrix", 256, matrix);
    study("reduction", 1000000, reduction);
    study("false-sharing", 500000, counters);
    study("scheduling", 2000, scheduling);
    if (!config.output.empty()) {
        const auto dir = filesystem::path(config.output).parent_path();
        if (!dir.empty()) {
            filesystem::create_directories(dir);
        }
        ofstream file(config.output);
        file << report.csv.str();
        file.close();
        if (!file) {
            throw runtime_error("cannot write " + config.output);
        }
    }
}
} // namespace bench
