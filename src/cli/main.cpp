#include "suite.hpp"
#include <algorithm>
#include <charconv>
#include <iostream>
#include <set>
#include <stdexcept>
#include <thread>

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

Size number(const std::string &token, bool zero = false) {
    Size n = 0;
    auto end = token.data() + token.size();
    auto parsed = std::from_chars(token.data(), end, n);
    if (parsed.ec != std::errc{} || parsed.ptr != end || (!zero && !n))
        throw std::invalid_argument("invalid integer '" + token + "'");
    return n;
}
std::vector<Size> list(const std::string &text) {
    std::vector<Size> values;
    for (Size pos = 0;;) {
        auto next = text.find(',', pos);
        auto value = number(text.substr(pos, next - pos));
        if (std::find(values.begin(), values.end(), value) != values.end())
            throw std::invalid_argument("duplicate list value");
        values.push_back(value);
        if (next == std::string::npos)
            return values;
        pos = next + 1;
    }
}
} // namespace

int main(int argc, char **argv) {
    try {
        if (argc == 1 || std::find(argv + 1, argv + argc, std::string("--help")) != argv + argc) {
            std::cout << help;
            return 0;
        }
        bench::Config c;
        c.command = argv[1];
        if (c.command == "info" && argc == 2) {
            std::cout << bench::environment() << '\n';
            return 0;
        }
        const bool all = c.command == "benchmark", matrix = c.command == "matrix",
                   reduction = c.command == "reduction";
        if (!all && !matrix && !reduction && c.command != "false-sharing" &&
            c.command != "scheduling")
            throw std::invalid_argument("unknown command or invalid info arguments");
        auto workers = std::clamp(std::thread::hardware_concurrency(), 1u, 4u);
        if (all) {
            c.output = "results/run.csv";
            for (Size n = 1; n < workers; n *= 2)
                c.threads.push_back(n);
            c.tiles = {8, 16, 32, 64};
        } else
            c.tiles = {32};
        c.threads.push_back(workers);
        std::set<std::string> seen;
        for (int i = 2; i < argc; i += 2) {
            std::string key = argv[i];
            if (i + 1 >= argc || !seen.insert(key).second)
                throw std::invalid_argument("missing value or duplicate option " + key);
            std::string value = argv[i + 1];
            if (value.empty() || value.rfind("--", 0) == 0)
                throw std::invalid_argument("missing value for " + key);
            if (key == "--threads")
                c.threads = list(value);
            else if (key == "--size")
                c.sizes = list(value);
            else if (key == "--repeat")
                c.repeat = number(value);
            else if (key == "--warmup")
                c.warmup = number(value, true);
            else if (key == "--output")
                c.output = value;
            else if (key == "--tile" && (matrix || all))
                c.tiles = list(value);
            else if (key == "--chunk" && (matrix || all || reduction))
                c.chunk = number(value);
            else if (key == "--rows" && matrix)
                c.rows = number(value);
            else if (key == "--inner" && matrix)
                c.inner = number(value);
            else if (key == "--cols" && matrix)
                c.cols = number(value);
            else
                throw std::invalid_argument("unsupported option " + key);
        }
        if (*std::max_element(c.threads.begin(), c.threads.end()) > 256 || c.repeat > 100000 ||
            c.warmup > 100000)
            throw std::invalid_argument("maximum 256 workers and 100000 iterations");
        bench::run(c);
    } catch (const std::exception &e) {
        std::cerr << "coreexec: " << e.what() << ". See --help\n";
        return 1;
    }
}
