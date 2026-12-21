/**
 * @file basis.cc
 * @brief Computes compact Cox-de Boor tables and their derivative rows.
 * @details C++20 adaptation of SolidCore geometry and NVIDIA USD BRep v1.0.1 SMLib. See
 * solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "basis.h"

#include "basis-rows.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace XOS::TS::Solid {

namespace {
/**
 * @brief Upper bound on a direction's stored knots, including repetitions.
 */
constexpr std::size_t kMaxKnots = 1u << 18;

/**
 * @brief Checks dimensions, range, monotonicity and multiplicity.
 * @param degree Polynomial degree.
 * @param knots Full sequence.
 * @return Whether the basis has finite, nonempty support.
 */
bool ValidKnots(unsigned degree, std::span<const double> knots) noexcept {
    if (!degree || degree > Basis::MaxDegree() || knots.size() < 2 * (degree + 1) ||
        knots.size() > kMaxKnots) {
        return false;
    }
    const auto count = knots.size() - degree - 1;
    if (!(knots[degree] < knots[count]) || !std::isfinite(knots.back() - knots.front())) {
        return false;
    }
    unsigned run = 0;
    for (std::size_t i = 0; i < knots.size(); ++i) {
        if (!std::isfinite(knots[i]) || (i && knots[i] < knots[i - 1])) {
            return false;
        }
        run = i && knots[i] == knots[i - 1] ? run + 1 : 1;
        if (run > degree + 1) {
            return false;
        }
    }
    return true;
}
}

/**
 * @brief Stores one validated parameter space.
 * @param degree Polynomial degree.
 * @param knots Full sequence to adopt.
 */
Basis::Basis(unsigned degree, std::vector<double>&& knots) noexcept
    : degree_(degree), knots_(std::move(knots)) {
}

/**
 * @brief Validates all knot data once, outside the sampling loops.
 * @param degree Polynomial degree.
 * @param knots Sequence to copy on success.
 * @return An owned, nonempty parameter space if valid.
 */
std::optional<Basis> Basis::Create(unsigned degree, std::span<const double> knots) {
    if (!ValidKnots(degree, knots)) {
        return {};
    }
    return Basis(degree, {knots.begin(), knots.end()});
}

/**
 * @brief Validates a generated knot vector and retains its allocation.
 * @param degree Polynomial degree.
 * @param knots Complete sequence to adopt.
 * @return Validated space, or no value.
 */
std::optional<Basis> Basis::Adopt(unsigned degree, std::vector<double>&& knots) {
    if (!ValidKnots(degree, knots)) {
        return {};
    }
    return Basis(degree, std::move(knots));
}

/**
 * @brief Distributes all interior knots over equal intervals.
 * @param degree Polynomial degree.
 * @param count Requested control count, zero for a Bezier space.
 * @return A clamped basis or no value for unsupported dimensions.
 */
std::optional<Basis> Basis::Uniform(unsigned degree, std::size_t count) {
    if (!degree || degree > Basis::MaxDegree()) {
        return {};
    }
    if (!count) {
        count = degree + 1;
    }
    if (count <= degree || count > kMaxKnots - degree - 1) {
        return {};
    }
    std::vector<double> knots(count + degree + 1, 1.);
    std::fill_n(knots.begin(), degree + 1, 0.);
    for (std::size_t i = degree + 1; i < count; ++i) {
        knots[i] = double(i - degree) / double(count - degree);
    }
    return Basis(degree, std::move(knots));
}

/**
 * @brief Checks interpolation without assuming the outermost knots participate.
 * @return True when both boundary controls are interpolated.
 */
bool Basis::IsClamped() const noexcept {
    return knots_[1] == knots_[degree_] && knots_[Count()] == knots_[knots_.size() - 2];
}

/**
 * @brief Follows N_BasisFindSpan including the absolute end-span threshold.
 * @param t Native parameter.
 * @param left Choose a left limit instead of the default right limit.
 * @return Left span index.
 */
std::size_t Basis::Span(double t, bool left) const noexcept {
    constexpr double kEndTolerance = 1.e-12;
    std::size_t      low = degree_, high = Count();
    if (t >= knots_[high]) {
        auto span = high - 1;
        while (span > low && knots_[span + 1] < knots_[span] + kEndTolerance) {
            --span;
        }
        return span;
    }
    if (t <= knots_[low]) {
        auto span = low;
        while (span + 1 < high && knots_[span + 1] < knots_[span] + kEndTolerance) {
            ++span;
        }
        return span;
    }
    auto mid = (low + high) / 2;
    for (;;) {
        if (left ? t > knots_[mid + 1] : t >= knots_[mid + 1]) {
            low = mid;
        } else if (left ? t <= knots_[mid] : t < knots_[mid]) {
            high = mid;
        } else {
            return mid;
        }
        const auto next = (low + high) / 2;
        if (next == mid) {
            return mid;
        }
        mid = next;
    }
}

/**
 * @brief Builds derivatives in the order of sm_BasisDerivs.
 * @param t Native parameter.
 * @param order Highest requested order.
 * @param left Choose the preceding polynomial at repeated knots.
 * @return Local table with higher-than-degree derivatives set to zero.
 */
std::optional<BasisValues> Basis::Evaluate(double t, unsigned order, bool left) const noexcept {
    if (!std::isfinite(t) || order > 4) {
        return {};
    }
    const auto  span = Span(t, left);
    BasisValues result;
    result.first_ = span - degree_;
    auto& rows    = result.rows_;
    if (!Detail::FillBasisRows<true>(*this, span, t, order, rows)) {
        return {};
    }
    for (unsigned k = 0; k <= order; ++k) {
        for (unsigned j = 0; j <= degree_; ++j) {
            if (!std::isfinite(rows[k][j])) {
                return {};
            }
        }
    }
    return result;
}

}
