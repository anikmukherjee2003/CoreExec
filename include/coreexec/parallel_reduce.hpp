#pragma once

#include "parallel_for.hpp"

namespace coreexec {

template <class T, class Map, class Combine = std::plus<>>
T parallel_reduce(ThreadPool &pool, std::size_t first, std::size_t last, std::size_t grain, T init,
                  Map map, Combine combine = {}) {
    detail::chunks(
        pool, first, last, grain,
        [&](std::size_t i, std::size_t end) -> T {
            auto index = i;
            T local = std::invoke(map, index);
            while (++i < end) {
                index = i;
                local = std::invoke(combine, std::move(local), std::invoke(map, index));
            }
            return local;
        },
        [&](auto &result) { init = std::invoke(combine, std::move(init), result.get()); });
    return init;
}
} // namespace coreexec
