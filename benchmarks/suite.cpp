#include "suite.hpp"
#include "build_flags.hpp"
#include "coreexec/coreexec.hpp"
#include "measure.hpp"
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <sys/utsname.h>

namespace bench {
using namespace coreexec;
std::string environment() {
    std::ifstream cpu("/proc/cpuinfo");
    std::string line, model = "unknown";
    while (std::getline(cpu, line)) {
        if (line.rfind("model name", 0) == 0) {
            model = line.substr(line.find(':') + 2);
            break;
        }
    }
    struct utsname os{};
    uname(&os);
    std::ostringstream out;
    out << model << " | logical CPUs " << std::thread::hardware_concurrency() << " | " << os.sysname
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
    const Config &cfg;
    std::ostringstream csv;
    std::string host = environment();
    explicit Report(const Config &c) : cfg(c) {
        csv << "study,variant,size,rows,inner,cols,threads,tile,chunk,warmup,repeat,median_ms,mad_"
               "ms,speedup,efficiency,tasks_s,ns_task,environment,scheduler\n";
        std::cout << host << "\n";
    }
    void row(std::string study, std::string name, Size n, Size workers, Timing t, double base = 0,
             Size tile = 0, Size chunk = 0, Size tasks = 0) {
        const auto ratio = base / t.median_ms;
        csv << std::setprecision(10) << study << ',' << name << ',' << n << ',';
        if (study == "matrix")
            csv << (cfg.rows ? cfg.rows : n) << ',' << (cfg.inner ? cfg.inner : n) << ','
                << (cfg.cols ? cfg.cols : n);
        else
            csv << ",,";
        csv << ',' << workers << ',' << tile << ',' << chunk << ',' << cfg.warmup << ','
            << cfg.repeat << ',' << t.median_ms << ',' << t.mad_ms << ',';
        if (base)
            csv << ratio;
        csv << ',';
        if (base)
            csv << ratio / workers;
        csv << ',';
        if (tasks)
            csv << tasks * 1000.0 / t.median_ms;
        csv << ',';
        if (tasks)
            csv << t.median_ms * 1e6 / tasks;
        csv << ",\"";
        for (char ch : host) {
            if (ch == '"')
                csv << '"';
            csv << ch;
        }
        csv << "\","
            << (name == "serial" || name == "blocked" ? "serial" : scheduler_name(cfg.scheduler))
            << '\n';
        std::cout << study << " " << name;
        if (study == "matrix")
            std::cout << " shape=" << (cfg.rows ? cfg.rows : n) << 'x'
                      << (cfg.inner ? cfg.inner : n) << 'x' << (cfg.cols ? cfg.cols : n);
        else
            std::cout << " n=" << n;
        std::cout << " threads=" << workers;
        if (tile)
            std::cout << " tile=" << tile;
        std::cout << " median=" << t.median_ms << " ms MAD=" << t.mad_ms << " ms";
        if (base)
            std::cout << " speedup=" << ratio << " efficiency=" << ratio / workers;
        if (tasks)
            std::cout << " tasks/s=" << tasks * 1000.0 / t.median_ms
                      << " ns/task=" << t.median_ms * 1e6 / tasks;
        std::cout << '\n';
    }
};

void matrix(Report &r, Size n) {
    const auto &c = r.cfg;
    const auto m = c.rows ? c.rows : n, k = c.inner ? c.inner : n, p = c.cols ? c.cols : n;
    if (std::max({m, k, p}) > 8192)
        throw std::invalid_argument("CLI matrix dimension exceeds 8192");
    const auto a = generate_matrix(m, k, 42), b = generate_matrix(k, p, 17);
    Matrix reference(m, p), out(m, p);
    multiply(a, b, reference);
    // Every trial must write every cell. A previous correct product would
    // otherwise hide missing rows or even an entirely skipped kernel.
    auto reset = [&] { std::fill_n(out[0], out.values().size(), 1e9); };
    reset();
    auto test = [&](ThreadPool *pool, Size tile, Size grain) {
        return measure(
            c.warmup, c.repeat,
            [&] {
                multiply(a, b, out, pool, tile, grain);
                return &out;
            },
            [&](auto result) {
                const bool valid = result->values() == reference.values();
                reset();
                return valid;
            });
    };
    auto serial = test(nullptr, 0, 1);
    r.row("matrix", "serial", n, 1, serial, serial.median_ms);
    std::vector<double> bases;
    for (auto tile : c.tiles) {
        auto t = test(nullptr, tile, 1);
        bases.push_back(t.median_ms);
        r.row("matrix", "blocked", n, 1, t, t.median_ms, tile);
    }
    for (auto w : c.threads) {
        ThreadPool pool(w, c.scheduler);
        auto grain = c.chunk ? c.chunk : 1 + (m - 1) / w;
        r.row("matrix", "parallel", n, w, test(&pool, 0, grain), serial.median_ms, 0, grain);
        for (Size i = 0; i < c.tiles.size(); ++i)
            r.row("matrix", "parallel_blocked", n, w, test(&pool, c.tiles[i], grain), bases[i],
                  c.tiles[i], grain);
    }
}

void reduction(Report &r, Size n) {
    if (n > 100000000)
        throw std::invalid_argument("maximum 100000000 elements");
    Array data(n);
    for (Size i = 0; i < n; ++i)
        data[i] = static_cast<int>(i % 101) - 49;
    // Each complete period sums to 101. Validate both kernels independently.
    const std::int64_t tail = n % 101;
    const std::int64_t expected = static_cast<std::int64_t>(n - n % 101) + tail * (tail - 99) / 2;
    auto check = [&](auto v) { return v == expected; };
    const auto &c = r.cfg;
    auto serial = measure(c.warmup, c.repeat, [&] { return serial_sum(data); }, check);
    r.row("reduction", "serial", n, 1, serial, serial.median_ms);
    for (auto w : c.threads) {
        ThreadPool pool(w, c.scheduler);
        auto grain = c.chunk ? c.chunk : 1 + (n - 1) / (4 * w);
        auto timing = measure(c.warmup, c.repeat, [&] { return sum(pool, data, grain); }, check);
        r.row("reduction", "parallel", n, w, timing, serial.median_ms, 0, grain);
    }
}

void counters(Report &r, Size n) {
    for (auto w : r.cfg.threads) {
        ThreadPool pool(w, r.cfg.scheduler);
        for (bool padded : {false, true}) {
            auto t = measure(
                r.cfg.warmup, r.cfg.repeat, [&] { return count_updates(pool, n, padded); },
                [&](auto v) { return v == std::uint64_t{n} * w; });
            r.row("false-sharing", padded ? "separated" : "adjacent", n, w, t);
        }
    }
}

void scheduling(Report &r, Size n) {
    if (n > 1000000)
        throw std::invalid_argument("maximum 1000000 scheduling tasks");
    for (auto w : r.cfg.threads) {
        ThreadPool pool(w, r.cfg.scheduler);
        std::vector<std::future<int>> results;
        results.reserve(n);
        auto t = measure(
            r.cfg.warmup, r.cfg.repeat,
            [&] {
                results.clear();
                for (Size i = 0; i < n; ++i)
                    results.push_back(pool.submit([] { return 1; }));
                Size total = 0;
                for (auto &f : results)
                    total += f.get();
                return total;
            },
            [&](auto total) { return total == n; });
        r.row("scheduling", "batch", n, w, t, 0, 0, 1, n);
    }
}
} // namespace

void run(const Config &c) {
    Report report(c);
    auto study = [&](std::string name, Size fallback, auto fn) {
        if (c.command != "benchmark" && c.command != name)
            return;
        if (c.sizes.empty())
            fn(report, fallback);
        else
            for (auto n : c.sizes)
                fn(report, n);
    };
    study("matrix", 256, matrix);
    study("reduction", 1000000, reduction);
    study("false-sharing", 500000, counters);
    study("scheduling", 2000, scheduling);
    save(c, report.csv.str());
}

void save(const Config &c, const std::string &csv) {
    if (!c.output.empty()) {
        auto dir = std::filesystem::path(c.output).parent_path();
        if (!dir.empty())
            std::filesystem::create_directories(dir);
        std::ofstream file(c.output);
        file << csv;
        file.close();
        if (!file)
            throw std::runtime_error("cannot write " + c.output);
    }
}
} // namespace bench
