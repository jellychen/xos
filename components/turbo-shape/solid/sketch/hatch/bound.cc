/**
 * @file bound.cc
 * @brief Tracks strict endpoint ordering through sums, products and quotients.
 * @details C++20 adaptation of SolidCore planar hatching. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "bound.h"

#include "budget.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>

namespace XOS::TS::Solid::Detail::Hatch {

namespace {

/**
 * @brief Positive floating point infinity for outward rounding.
 */
constexpr double kInfinity = std::numeric_limits<double>::infinity();

/**
 * @brief Checks both limits after outward rounding.
 * @param lo Lower limit.
 * @param hi Upper limit.
 * @param open Whether both limits exclude the true result.
 * @return Validated enclosure.
 * @throws Refusal On a nonfinite or inverted result.
 */
Bound Checked(double lo, double hi, bool open = false) {
    Require(std::isfinite(lo) && std::isfinite(hi) && lo <= hi);
    return {lo, hi, open, open};
}

/**
 * @brief Rounds one side by one unit when the residual is nonzero.
 * @param value Rounded result.
 * @param error Signed exact residual.
 * @return Smallest bracket supported by the residual.
 * @throws Refusal On overflow.
 */
Bound Rounded(double value, double error) {
    Require(std::isfinite(error));
    return Checked(
        error < 0. ? std::nextafter(value, -kInfinity) : value,
        error > 0. ? std::nextafter(value, kInfinity) : value,
        error != 0.);
}

/**
 * @brief Returns the exponent of the lowest possible significand bit.
 * @param value Finite scalar.
 * @return Quantum exponent including subnormals.
 */
int Quantum(double value) noexcept {
    const int field = int((std::bit_cast<std::uint64_t>(value) >> 52) & 2047);
    return std::max(field, 1) - 1075;
}

/**
 * @brief Encloses the four corner products or quotients, preserving ties at closed endpoints.
 * @param left First enclosure.
 * @param right Second enclosure.
 * @return Full range of the operation.
 * @throws Refusal On overflow.
 */
template <bool Divide>
Bound Combine(Bound left, Bound right) {
    Bound      range{kInfinity, -kInfinity, true, true};
    const auto include = [&](double a, bool aOpen, double b, bool bOpen) {
        Bound part;
        if constexpr (Divide) {
            const double v = a / b;
            part           = (a == 0. || std::abs(b) == 1. || a == b || a == -b)
                                 ? Checked(v, v)
                                 : Checked(std::nextafter(v, -kInfinity), std::nextafter(v, kInfinity), true);
        } else {
            part = Bound::Product(a, b);
        }
        const bool open = (aOpen && (Divide || b != 0.)) || (bOpen && a != 0.);
        if (part.lo_ <= range.lo_) {
            range.low_open_ = (open || part.low_open_) && (part.lo_ < range.lo_ || range.low_open_);
            range.lo_       = std::min(range.lo_, part.lo_);
        }
        if (part.hi_ >= range.hi_) {
            range.high_open_ =
                (open || part.high_open_) && (part.hi_ > range.hi_ || range.high_open_);
            range.hi_ = std::max(range.hi_, part.hi_);
        }
    };
    include(left.lo_, left.low_open_, right.lo_, right.low_open_);
    const bool x = left.lo_ != left.hi_ || left.low_open_ != left.high_open_;
    const bool y = right.lo_ != right.hi_ || right.low_open_ != right.high_open_;
    if (y) {
        include(left.lo_, left.low_open_, right.hi_, right.high_open_);
    }
    if (x) {
        include(left.hi_, left.high_open_, right.lo_, right.low_open_);
        if (y) {
            include(left.hi_, left.high_open_, right.hi_, right.high_open_);
        }
    }
    return range;
}
}

/**
 * @brief Encloses an exact sum using its rounding residual.
 * @param a First addend.
 * @param b Second addend.
 * @return Enclosure of a plus b.
 * @throws Refusal On overflow.
 */
Bound Bound::Sum(double a, double b) {
    const double value = a + b, part = value - a;
    return Rounded(value, (a - (value - part)) + (b - part));
}

/**
 * @brief Encloses a product with an explicit fused residual.
 * @param a First factor.
 * @param b Second factor.
 * @return Enclosure of a times b.
 * @throws Refusal On overflow.
 */
Bound Bound::Product(double a, double b) {
    const double value = a * b;
    if (a == 0. || b == 0. || std::abs(a) == 1. || std::abs(b) == 1.) {
        return Checked(value, value);
    }
    if (Quantum(a) + Quantum(b) < -1074) {
        return Checked(std::nextafter(value, -kInfinity), std::nextafter(value, kInfinity));
    }
    return Rounded(value, std::fma(a, b, -value));
}

/**
 * @brief Adds enclosures in endpoint order.
 * @param rhs Other enclosure.
 * @return Sum including endpoint flags.
 * @throws Refusal On overflow.
 */
Bound Bound::Add(Bound rhs) const {
    const auto low  = Sum(lo_, rhs.lo_);
    const auto high = Sum(hi_, rhs.hi_);
    return {
        low.lo_,
        high.hi_,
        low.low_open_ || low_open_ || rhs.low_open_,
        high.high_open_ || high_open_ || rhs.high_open_};
}

/**
 * @brief Multiplies two enclosures.
 * @param rhs Second factor.
 * @return Enclosing product.
 * @throws Refusal On overflow.
 */
Bound Bound::Mul(Bound rhs) const {
    return Combine<false>(*this, rhs);
}

/**
 * @brief Divides by an enclosure strictly away from zero.
 * @param rhs Divisor.
 * @return Enclosing quotient.
 * @throws Refusal On a zero crossing or overflow.
 */
Bound Bound::Div(Bound rhs) const {
    Require(rhs.lo_ > 0. || rhs.hi_ < 0.);
    return Combine<true>(*this, rhs);
}

/**
 * @brief Decides the sign without a geometric epsilon.
 * @return Negative one, zero or positive one.
 * @throws Refusal If both signs remain possible.
 */
int Bound::Sign() const {
    if (lo_ > 0. || (lo_ == 0. && low_open_)) {
        return 1;
    }
    if (hi_ < 0. || (hi_ == 0. && high_open_)) {
        return -1;
    }
    Require(lo_ == 0. && hi_ == 0.);
    return 0;
}

/**
 * @brief Finds the representative used to emit a boundary contact.
 * @return Midpoint of the enclosure.
 * @throws Refusal On a nonfinite or out-of-range result.
 */
double Bound::Middle() const {
    const auto value = lo_ + (hi_ - lo_) * .5;
    Require(value >= lo_ && value <= hi_);
    return value;
}

/**
 * @brief Computes an orientation from enclosures of the original coordinate differences.
 * @param a First point.
 * @param b Second point.
 * @param p Query point.
 * @return Sign of the planar determinant.
 * @throws Refusal If unresolved.
 */
int Orient(glm::dvec2 a, glm::dvec2 b, glm::dvec2 p) {
    const auto x = Bound::Sum(b.x, -a.x), y = Bound::Sum(b.y, -a.y);
    return x.Mul(Bound::Sum(p.y, -a.y)).Sub(y.Mul(Bound::Sum(p.x, -a.x))).Sign();
}

}
