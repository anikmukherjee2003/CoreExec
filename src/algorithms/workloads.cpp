#include "coreexec/workloads.hpp"
#include "coreexec/parallel_reduce.hpp"
#include <algorithm>
#include <atomic>
#include <limits>
#include <memory>
#include <numeric>
#include <random>
#include <stdexcept>

namespace coreexec {
using namespace std;

Matrix::Matrix(size_t rows, size_t cols) : cols_(cols) {
    if (!rows || !cols || rows > values_.max_size() / cols) {
        throw invalid_argument("invalid matrix dimensions");
    }
    values_.resize(rows * cols);
}

Matrix generate_matrix(size_t rows, size_t cols, unsigned seed) {
    Matrix matrix(rows, cols);
    mt19937 generator(seed);
    for (size_t row = 0; row < rows; ++row) {
        for (size_t col = 0; col < cols; ++col) {
            matrix[row][col] = static_cast<int>(generator() % 17) - 8;
        }
    }
    return matrix;
}

namespace {
using Index = size_t;

void multiply_naive(const Matrix &left, const Matrix &right, Matrix &output, Index first_row,
                    Index last_row) {
    for (Index row = first_row; row < last_row; ++row) {
        for (Index col = 0; col < right.cols(); ++col) {
            double value = 0.0;
            for (Index inner = 0; inner < left.cols(); ++inner) {
                value += left[row][inner] * right[inner][col];
            }
            output[row][col] = value;
        }
    }
}

void multiply_blocked(const Matrix &left, const Matrix &right, Matrix &output, Index first_row,
                      Index last_row, Index tile) {
    for (Index row = first_row; row < last_row; ++row) {
        fill_n(output[row], right.cols(), 0.0);
    }

    for (Index row_start = first_row; row_start < last_row;) {
        const auto row_end = row_start + min(tile, last_row - row_start);
        for (Index inner_start = 0; inner_start < left.cols();) {
            const auto inner_end = inner_start + min(tile, left.cols() - inner_start);
            for (Index col_start = 0; col_start < right.cols();) {
                const auto col_end = col_start + min(tile, right.cols() - col_start);

                // Traverse contiguous columns of the right and output matrices.
                for (Index row = row_start; row < row_end; ++row) {
                    for (Index inner = inner_start; inner < inner_end; ++inner) {
                        const double value = left[row][inner];
                        for (Index col = col_start; col < col_end; ++col) {
                            output[row][col] += value * right[inner][col];
                        }
                    }
                }

                col_start = col_end;
            }
            inner_start = inner_end;
        }
        row_start = row_end;
    }
}

constexpr Index cache_line_size = 64;

template <Index CountersPerLine>
struct alignas(cache_line_size) CounterLine {
    atomic<uint64_t> counters[CountersPerLine];
};

template <Index CountersPerLine>
uint64_t update_counters(ThreadPool &pool, Index iterations) {
    const auto line_count = (pool.size() - 1) / CountersPerLine + 1;
    auto lines = make_unique<CounterLine<CountersPerLine>[]>(line_count);
    for (Index index = 0; index < pool.size(); ++index) {
        lines[index / CountersPerLine].counters[index % CountersPerLine].store(
            0, memory_order_relaxed);
    }

    parallel_for(pool, 0, pool.size(), 1, [&](Index index) {
        auto &counter = lines[index / CountersPerLine].counters[index % CountersPerLine];
        for (Index iteration = 0; iteration < iterations; ++iteration) {
            counter.fetch_add(1, memory_order_relaxed);
        }
    });

    uint64_t total = 0;
    for (Index index = 0; index < pool.size(); ++index) {
        total += lines[index / CountersPerLine].counters[index % CountersPerLine].load(
            memory_order_relaxed);
    }
    return total;
}
} // namespace

void multiply(const Matrix &left, const Matrix &right, Matrix &output, ThreadPool *pool, Index tile,
              Index rows_per_task) {
    if (!left.rows() || left.cols() != right.rows() || output.rows() != left.rows() ||
        output.cols() != right.cols() || &output == &left || &output == &right || !rows_per_task) {
        throw invalid_argument("incompatible matrix shapes, aliased output or zero row chunk");
    }

    auto multiply_rows = [&](Index first, Index last) {
        if (tile) {
            multiply_blocked(left, right, output, first, last, tile);
        } else {
            multiply_naive(left, right, output, first, last);
        }
    };
    if (pool) {
        detail::chunks(*pool, 0, left.rows(), rows_per_task, multiply_rows,
                       [](auto &result) { result.get(); });
    } else {
        multiply_rows(0, left.rows());
    }
}

int64_t sum(const Array &data) {
    return accumulate(data.begin(), data.end(), int64_t{0});
}

int64_t sum(ThreadPool &pool, const Array &data, Index grain) {
    return parallel_reduce(pool, 0, data.size(), grain, int64_t{0},
                           [&](Index index) { return data[index]; });
}

uint64_t count_updates(ThreadPool &pool, Index iterations, bool separated) {
    if (iterations > numeric_limits<uint64_t>::max() / pool.size()) {
        throw overflow_error("counter total too large");
    }
    return separated ? update_counters<1>(pool, iterations) : update_counters<8>(pool, iterations);
}
} // namespace coreexec
