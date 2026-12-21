/**
 * @file banded.cc
 * @brief Stores the active LU diagonals and solves without dense workspace.
 * @details C++20 adaptation of NVIDIA USD BRep v1.0.1 SMLib and SolidCore geometry. See
 * solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "banded.h"

#include "band-lu.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace XOS::TS::Solid {

namespace {

/**
 * @brief Multiplies active lower and upper prefixes in increasing source column order.
 * @param row Matrix row positioned at the pivot column.
 * @param column Matrix column positioned at the pivot row.
 * @param count Number of preceding terms shared by the two bands.
 * @param stride Packed distance between consecutive entries of one column.
 * @return Ordered inner product, rounded separately from the subsequent subtraction.
 */
double
Product(const double* row, const double* column, std::size_t count, std::size_t stride) noexcept {
    double sum = 0.;
    for (auto k = count; k > 0; --k) {
        sum += *(row - k) * *(column - k * stride);
    }
    return sum;
}
}

/**
 * @brief Forms the upper row followed by the lower column without pivoting.
 * @param rows Packed square matrix, overwritten with triangular factors.
 * @param band Number of diagonals on each side of the main diagonal.
 * @return True when all divisions required to form the lower triangle are supported.
 */
bool Detail::FactorBand(std::span<double> rows, std::size_t band) noexcept {
    if (rows.empty() || band > (rows.size() - 1) / 2) {
        return false;
    }
    const std::size_t width = 2 * band + 1, stride = width - 1;
    if (rows.size() % width) {
        return false;
    }
    const std::size_t size = rows.size() / width;
    for (std::size_t i = 0; i < size; ++i) {
        auto*      pivot = rows.data() + i * width + band;
        const auto last  = std::min(band, size - i - 1);
        for (std::size_t j = 0; j <= last; ++j) {
            const auto count = std::min(i, band - j);
            pivot[j] -= Product(pivot, pivot + j, count, stride);
        }
        if (last && std::abs(*pivot) < 1.e-9) {
            return false;
        }
        for (std::size_t j = 1; j <= last; ++j) {
            const auto count = std::min(i, band - j);
            auto*      entry = pivot + j * stride;
            *entry           = (*entry - Product(entry, pivot, count, stride)) / *pivot;
        }
    }
    return true;
}

/**
 * @brief Builds the band factors from a finite matrix with positive pivots.
 * @param size Number of equations.
 * @param band Half bandwidth.
 * @param rows Borrowed rows with centered diagonal entries.
 * @param leastPivot Minimum relative pivot.
 * @return Owned factors or no value when elimination is unsafe.
 */
std::optional<BandedFactor> BandedFactor::Create(
    std::size_t             size,
    std::size_t             band,
    std::span<const double> rows,
    double                  leastPivot) {
    constexpr double kPivot = 1.e-9;
    if (!size || band > (std::numeric_limits<std::size_t>::max() - 1) / 2 ||
        !(leastPivot > 0. && std::isfinite(leastPivot))) {
        return {};
    }
    const std::size_t width = band * 2 + 1;
    if (rows.size() / width != size || rows.size() % width) {
        return {};
    }
    double peak = 0.;
    for (std::size_t i = band; i < rows.size(); i += width) {
        peak = std::max(peak, std::abs(rows[i]));
    }
    if (!(peak > 0.)) {
        return {};
    }
    BandedFactor result;
    result.scale_ = kPivot / leastPivot / peak;
    if (!(result.scale_ > 0. && std::isfinite(result.scale_))) {
        return {};
    }
    result.band_  = band;
    auto& factors = result.factors_;
    factors.resize(rows.size());
    bool finite = true;
    for (std::size_t i = 0; i < rows.size(); ++i) {
        finite &= std::isfinite(rows[i]);
        factors[i] = rows[i] * result.scale_;
    }
    if (!finite) {
        return {};
    }

    if (!Detail::FactorBand(factors, band)) {
        return {};
    }
    for (std::size_t i = band; i < factors.size(); i += width) {
        if (!(factors[i] >= kPivot && std::isfinite(factors[i]))) {
            return {};
        }
    }
    return result;
}

/**
 * @brief Applies both triangular substitutions in a single solution buffer.
 * @param right Borrowed samples in row order.
 * @return Finite solution or no value for mismatched or invalid samples.
 */
std::optional<std::vector<double>> BandedFactor::Solve(std::span<const double> right) const {
    const std::size_t width = band_ * 2 + 1, size = factors_.size() / width;
    if (!size || right.size() != size) {
        return {};
    }
    std::vector<double> solution;
    solution.reserve(size);
    for (std::size_t i = 0; i < size; ++i) {
        const auto* pivot = factors_.data() + i * width + band_;
        double      sum   = 0.;
        for (std::size_t k = std::min(i, band_); k > 0; --k) {
            sum += *(pivot - k) * solution[i - k];
        }
        solution.push_back(right[i] * scale_ - sum);
    }
    for (std::size_t i = size; i-- > 0;) {
        const auto* pivot = factors_.data() + i * width + band_;
        double      sum   = 0.;
        const auto  count = std::min(band_, size - i - 1);
        for (std::size_t k = 1; k <= count; ++k) {
            sum += pivot[k] * solution[i + k];
        }
        const double value = solution[i] - sum;
        if (!Detail::SafeQuotient(value, *pivot)) {
            return {};
        }
        solution[i] = value / *pivot;
        if (!std::isfinite(solution[i])) {
            return {};
        }
    }
    return solution;
}

/**
 * @brief Factors and solves one finite banded system.
 * @param size Number of unknowns.
 * @param band Half bandwidth.
 * @param rows Borrowed matrix entries.
 * @param right Borrowed samples.
 * @param leastPivot Positive relative pivot floor.
 * @return Solution or no value on a failed factorization or substitution.
 */
std::optional<std::vector<double>> SolveBanded(
    std::size_t             size,
    std::size_t             band,
    std::span<const double> rows,
    std::span<const double> right,
    double                  leastPivot) {
    if (right.size() != size) {
        return {};
    }
    const auto factor = BandedFactor::Create(size, band, rows, leastPivot);
    if (!factor) {
        return {};
    }
    return factor->Solve(right);
}

}
