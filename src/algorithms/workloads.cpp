#include "coreexec/workloads.hpp"
#include "coreexec/parallel_reduce.hpp"
#include <atomic>
#include <limits>
#include <numeric>
#include <random>

namespace coreexec {
Matrix::Matrix(std::size_t rows, std::size_t cols) : cols_(cols) {
    if (!rows || !cols || rows > values_.max_size() / cols)
        throw std::invalid_argument("invalid matrix dimensions");
    values_.resize(rows * cols);
}

Matrix generate_matrix(std::size_t rows, std::size_t cols, unsigned seed) {
    Matrix a(rows, cols);
    std::mt19937 gen(seed);
    for (std::size_t i = 0; i < rows; ++i)
        for (std::size_t j = 0; j < cols; ++j)
            a[i][j] = static_cast<int>(gen() % 17) - 8;
    return a;
}

namespace {
using Index = std::size_t;
void naive(const Matrix &a, const Matrix &b, Matrix &out, Index begin, Index end) {
    for (auto i = begin; i < end; ++i)
        for (Index j = 0; j < b.cols(); ++j) {
            double value = 0;
            for (Index k = 0; k < a.cols(); ++k)
                value += a[i][k] * b[k][j];
            out[i][j] = value;
        }
}

void blocked(const Matrix &a, const Matrix &b, Matrix &out, Index begin, Index end, Index tile) {
    for (auto i = begin; i < end; ++i)
        std::fill_n(out[i], b.cols(), 0.0);
    for (auto ii = begin; ii < end;) {
        const auto row_end = ii + std::min(tile, end - ii);
        for (Index kk = 0; kk < a.cols();) {
            const auto inner_end = kk + std::min(tile, a.cols() - kk);
            for (Index jj = 0; jj < b.cols();) {
                const auto col_end = jj + std::min(tile, b.cols() - jj);
                for (auto i = ii; i < row_end; ++i)
                    for (auto k = kk; k < inner_end; ++k) {
                        const double x = a[i][k];
                        for (auto j = jj; j < col_end; ++j)
                            out[i][j] += x * b[k][j];
                    }
                jj = col_end;
            }
            kk = inner_end;
        }
        ii = row_end;
    }
}

template <Index N> struct alignas(64) Line {
    std::atomic<std::uint64_t> counters[N];
};

template <Index N> std::uint64_t update(ThreadPool &pool, Index iterations) {
    auto lines = std::make_unique<Line<N>[]>((pool.size() - 1) / N + 1);
    for (Index i = 0; i < pool.size(); ++i)
        lines[i / N].counters[i % N].store(0, std::memory_order_relaxed);
    parallel_for(pool, 0, pool.size(), 1, [&](Index i) {
        auto &counter = lines[i / N].counters[i % N];
        for (Index j = 0; j < iterations; ++j)
            counter.fetch_add(1, std::memory_order_relaxed);
    });
    std::uint64_t total = 0;
    for (Index i = 0; i < pool.size(); ++i)
        total += lines[i / N].counters[i % N].load(std::memory_order_relaxed);
    return total;
}
} // namespace

void multiply(const Matrix &a, const Matrix &b, Matrix &out, ThreadPool *pool, Index tile,
              Index rows_per_task) {
    if (!a.rows() || a.cols() != b.rows() || out.rows() != a.rows() || out.cols() != b.cols() ||
        &out == &a || &out == &b || !rows_per_task)
        throw std::invalid_argument("incompatible matrix shapes, aliased output or zero row chunk");
    auto run = [&](Index first, Index last) {
        if (tile)
            blocked(a, b, out, first, last, tile);
        else
            naive(a, b, out, first, last);
    };
    if (pool)
        detail::chunks(*pool, 0, a.rows(), rows_per_task, run, [](auto &f) { f.get(); });
    else
        run(0, a.rows());
}

std::int64_t sum(const Array &data) {
    return std::accumulate(data.begin(), data.end(), std::int64_t{0});
}
std::int64_t sum(ThreadPool &pool, const Array &data, Index grain) {
    return parallel_reduce(pool, 0, data.size(), grain, std::int64_t{0},
                           [&](Index i) { return data[i]; });
}

std::uint64_t count_updates(ThreadPool &pool, Index iterations, bool separated) {
    if (iterations > std::numeric_limits<std::uint64_t>::max() / pool.size())
        throw std::overflow_error("counter total too large");
    return separated ? update<1>(pool, iterations) : update<8>(pool, iterations);
}
} // namespace coreexec
