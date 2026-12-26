#include "suite.hpp"
#include <algorithm>
#include <charconv>
#include <iostream>
#include <set>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using namespace std;

namespace {
using bench::Size;

constexpr auto help = R"(Usage: coreexec COMMAND [OPTIONS]
  info          show CPU, OS and build
  matrix        compare naive and tiled products (default size 256)
  reduction     sum integers (default 1000000 elements)
  false-sharing compare counters (default 500000 increments per task)
  scheduling    measure minimal tasks (default 2000 tasks)
  benchmark     run all four studies

  --threads N[,N...]   workers, 1..256 (benchmark sweeps up to 4 by default)
  --size N[,N...]      override size for every selected study
  --repeat N           measured iterations (5)
  --warmup N           unmeasured iterations (1, zero allowed)
  --output PATH        CSV destination (benchmark defaults to results/run.csv)
  --tile N[,N...]      matrix block widths (32, benchmark 8,16,32,64)
  --chunk N            rows per task or reduction elements per task
  --rows M --inner K --cols N    matrix only, override individual dimensions
  --help               print this help
)";

Size parse_number(const string &token, bool allow_zero = false) {
    Size value = 0;
    const auto end = token.data() + token.size();
    const auto parsed = from_chars(token.data(), end, value);
    if (parsed.ec != errc{} || parsed.ptr != end || (!allow_zero && !value)) {
        throw invalid_argument("invalid integer '" + token + "'");
    }
    return value;
}

vector<Size> parse_size_list(const string &text) {
    vector<Size> values;
    for (Size pos = 0;;) {
        const auto next = text.find(',', pos);
        const auto value = parse_number(text.substr(pos, next - pos));
        if (find(values.begin(), values.end(), value) != values.end()) {
            throw invalid_argument("duplicate list value");
        }
        values.push_back(value);
        if (next == string::npos) {
            return values;
        }
        pos = next + 1;
    }
}
} // namespace

int main(int argc, char **argv) {
    try {
        if (argc == 1 || find(argv + 1, argv + argc, string("--help")) != argv + argc) {
            cout << help;
            return 0;
        }

        bench::Config config;
        config.command = argv[1];
        if (config.command == "info" && argc == 2) {
            cout << bench::environment() << '\n';
            return 0;
        }

        const bool is_benchmark = config.command == "benchmark";
        const bool is_matrix = config.command == "matrix";
        const bool is_reduction = config.command == "reduction";
        if (!is_benchmark && !is_matrix && !is_reduction && config.command != "false-sharing" &&
            config.command != "scheduling") {
            throw invalid_argument("unknown command or invalid info arguments");
        }

        const auto default_workers = clamp(thread::hardware_concurrency(), 1u, 4u);
        if (is_benchmark) {
            config.output = "results/run.csv";
            for (Size workers = 1; workers < default_workers; workers *= 2) {
                config.threads.push_back(workers);
            }
            config.tiles = {8, 16, 32, 64};
        } else {
            config.tiles = {32};
        }
        config.threads.push_back(default_workers);

        set<string> seen_options;
        for (int i = 2; i < argc; i += 2) {
            const string key = argv[i];
            if (i + 1 >= argc || !seen_options.insert(key).second) {
                throw invalid_argument("missing value or duplicate option " + key);
            }
            const string value = argv[i + 1];
            if (value.empty() || value.rfind("--", 0) == 0) {
                throw invalid_argument("missing value for " + key);
            }

            if (key == "--threads") {
                config.threads = parse_size_list(value);
            } else if (key == "--size") {
                config.sizes = parse_size_list(value);
            } else if (key == "--repeat") {
                config.repeat = parse_number(value);
            } else if (key == "--warmup") {
                config.warmup = parse_number(value, true);
            } else if (key == "--output") {
                config.output = value;
            } else if (key == "--tile" && (is_matrix || is_benchmark)) {
                config.tiles = parse_size_list(value);
            } else if (key == "--chunk" && (is_matrix || is_benchmark || is_reduction)) {
                config.chunk = parse_number(value);
            } else if (key == "--rows" && is_matrix) {
                config.rows = parse_number(value);
            } else if (key == "--inner" && is_matrix) {
                config.inner = parse_number(value);
            } else if (key == "--cols" && is_matrix) {
                config.cols = parse_number(value);
            } else {
                throw invalid_argument("unsupported option " + key);
            }
        }

        if (*max_element(config.threads.begin(), config.threads.end()) > 256 ||
            config.repeat > 100000 || config.warmup > 100000) {
            throw invalid_argument("maximum 256 workers and 100000 iterations");
        }

        bench::run(config);
    } catch (const exception &error) {
        cerr << "coreexec: " << error.what() << ". See --help\n";
        return 1;
    }
}
