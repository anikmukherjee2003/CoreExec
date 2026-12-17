#pragma once
#include "coreexec/workloads.hpp"
#include <cstddef>
#include <string>
#include <vector>

namespace bench {
using Size = std::size_t;
struct Config {
    std::string command, output;
    coreexec::SchedulerType scheduler = coreexec::SchedulerType::FIFO;
    bool compare = false;
    std::vector<Size> threads, sizes, tiles;
    Size repeat = 5, warmup = 1, chunk = 0, rows = 0, inner = 0, cols = 0;
};
void run(const Config &);
void compare(const Config &);
void save(const Config &, const std::string &);
inline std::int64_t serial_sum(const coreexec::Array &data) {
#if defined(__GNUC__) || defined(__clang__)
    // Prevent whole-program optimizers from reusing a prior sum.
    __asm__ __volatile__("" : : "r"(data.data()) : "memory");
#endif
    return coreexec::sum(data);
}
inline const char *scheduler_name(coreexec::SchedulerType type) {
    return type == coreexec::SchedulerType::FIFO ? "fifo" : "stealing";
}
std::string environment();
} // namespace bench
