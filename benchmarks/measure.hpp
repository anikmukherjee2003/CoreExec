#pragma once

#include <algorithm>
#include <chrono>
#include <cmath>
#include <stdexcept>
#include <vector>

namespace bench {

struct Timing {
    double median_ms;
    double mad_ms;
};

inline double median(std::vector<double> &values) {
    std::sort(values.begin(), values.end());
    auto mid = values.size() / 2;
    return (values[mid] + values[(values.size() - 1) / 2]) / 2;
}

template <class Run, class Check>
Timing measure(std::size_t warmup, std::size_t repeat, Run run, Check check) {
    using Clock = std::chrono::steady_clock;
    if (!repeat) {
        throw std::invalid_argument("no samples");
    }
    std::vector<double> times;
    times.reserve(repeat);

    auto sample = [&] {
        auto start = Clock::now();
        auto value = run();
        auto finish = Clock::now();
        if (!check(value)) {
            throw std::runtime_error("benchmark validation failed");
        }
        return std::chrono::duration<double, std::milli>(finish - start).count();
    };

    for (std::size_t i = 0; i < warmup; ++i) {
        sample();
    }
    for (std::size_t i = 0; i < repeat; ++i) {
        times.push_back(sample());
    }
    const auto center = median(times);
    if (center <= 0) {
        throw std::runtime_error("below clock resolution");
    }
    for (auto &t : times) {
        t = std::abs(t - center);
    }
    return {center, median(times)};
}
} // namespace bench
