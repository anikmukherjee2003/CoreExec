#pragma once

#include "thread_pool.hpp"
#include <algorithm>
#include <stdexcept>

namespace coreexec {
namespace detail {

// Drain even on partial submission or callback failure. Tasks borrow caller state.
template <class F, class Consume>
void chunks(ThreadPool &pool, std::size_t first, std::size_t last, std::size_t grain, F work,
            Consume consume) {
    if (!grain || last < first) {
        throw std::invalid_argument("invalid range or zero chunk size");
    }
    if (pool.is_worker()) {
        throw std::logic_error("blocking algorithm called on its own pool");
    }
    using Result = std::invoke_result_t<F &, std::size_t, std::size_t>;
    std::vector<std::future<Result>> pending;

    const auto length = last - first;
    const auto chunk_count = length / grain + (length % grain != 0);
    pending.reserve(chunk_count);

    try {
        while (first < last) {
            const auto end = first + std::min(grain, last - first);
            pending.push_back(pool.submit(std::ref(work), first, end));
            first = end;
        }
        for (auto &result : pending) {
            consume(result);
        }
    } catch (...) {
        for (auto &result : pending) {
            if (result.valid()) {
                result.wait();
            }
        }
        throw;
    }
}
} // namespace detail

template <class F>
void parallel_for(ThreadPool &pool, std::size_t first, std::size_t last, std::size_t grain, F fn) {
    detail::chunks(
        pool, first, last, grain,
        [&](std::size_t i, std::size_t end) {
            for (; i < end; ++i) {
                auto index = i;
                std::invoke(fn, index);
            }
        },
        [](auto &result) { result.get(); });
}
} // namespace coreexec
