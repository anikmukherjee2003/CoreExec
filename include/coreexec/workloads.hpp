#pragma once

#include "thread_pool.hpp"
#include <cstddef>
#include <cstdint>
#include <vector>

namespace coreexec {

class Matrix {
public:
    Matrix(std::size_t rows, std::size_t cols);
    std::size_t rows() const noexcept { return values_.size() / cols_; }
    std::size_t cols() const noexcept { return cols_; }
    double *operator[](std::size_t i) noexcept { return values_.data() + i * cols_; }
    const double *operator[](std::size_t i) const noexcept { return values_.data() + i * cols_; }
    const std::vector<double> &values() const noexcept { return values_; }

private:
    std::vector<double> values_;
    std::size_t cols_;
};

Matrix generate_matrix(std::size_t rows, std::size_t cols, unsigned seed);

// Null pool selects serial execution. Tile zero selects the naive kernel.
void multiply(const Matrix &left, const Matrix &right, Matrix &output, ThreadPool *pool = nullptr,
              std::size_t tile = 0, std::size_t rows_per_task = 1);

using Array = std::vector<std::int32_t>;
std::int64_t sum(const Array &data);
std::int64_t sum(ThreadPool &pool, const Array &data, std::size_t grain);
std::uint64_t count_updates(ThreadPool &pool, std::size_t iterations, bool separated);
} // namespace coreexec
