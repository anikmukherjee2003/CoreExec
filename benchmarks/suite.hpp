#pragma once
#include <cstddef>
#include <string>
#include <vector>

namespace bench {
using Size = std::size_t;
struct Config {
    std::string command, output;
    std::vector<Size> threads, sizes, tiles;
    Size repeat = 5, warmup = 1, chunk = 0, rows = 0, inner = 0, cols = 0;
};
void run(const Config &);
std::string environment();
} // namespace bench
