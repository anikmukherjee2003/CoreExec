#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace bench {

using Size = std::size_t;

struct Config {
    std::string command;
    std::string output;
    std::vector<Size> threads;
    std::vector<Size> sizes;
    std::vector<Size> tiles;
    Size repeat = 5;
    Size warmup = 1;
    Size chunk = 0;
    Size rows = 0;
    Size inner = 0;
    Size cols = 0;
};

void run(const Config &);
std::string environment();
} // namespace bench
