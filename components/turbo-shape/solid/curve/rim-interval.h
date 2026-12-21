/**
 * @file rim-interval.h
 * @brief Encloses every arithmetic step of rational boundary comparisons.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_CURVE_RIM_INTERVAL_H
#define TS_SOLID_CURVE_RIM_INTERVAL_H

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Closed binary64 enclosure with outward rounding at both ends.
 */
struct RimInterval {
    /**
     * @brief Lower and upper bounds.
     */
    double lo_, hi_;

    /**
     * @brief Checks ordering and rejects unbounded computations.
     * @return True for a nonempty finite enclosure.
     */
    [[nodiscard]] bool Valid() const noexcept {
        return lo_ <= hi_ && std::isfinite(lo_) && std::isfinite(hi_);
    }

    /**
     * @brief Encloses an input value with no arithmetic.
     * @param value Represented input.
     * @return Singleton.
     */
    [[nodiscard]] static RimInterval At(double value) noexcept {
        return {value, value};
    }

    /**
     * @brief Advances one representable value toward positive infinity.
     * @param x Rounded arithmetic result.
     * @return Successor, or the original nonfinite value.
     */
    [[nodiscard]] static double Up(double x) noexcept {
        static_assert(std::numeric_limits<double>::is_iec559);
        const auto bits      = std::bit_cast<std::uint64_t>(x);
        const auto magnitude = bits & 0x7fffffffffffffffULL;
        const auto next      = bits + 1 - ((bits >> 63) << 1);
        return std::bit_cast<double>(
            magnitude == 0 ? 1ULL : (magnitude >= 0x7ff0000000000000ULL ? bits : next));
    }

    /**
     * @brief Expands rounded endpoints by one representable value.
     * @param low Rounded lower bound.
     * @param high Rounded upper bound.
     * @return Enclosure including both rounding errors.
     */
    [[nodiscard]] static RimInterval Out(double low, double high) noexcept {
        return {-Up(-low), Up(high)};
    }

    /**
     * @brief Adds two enclosures.
     * @param b Second term.
     * @return Rounded sum.
     */
    [[nodiscard]] RimInterval operator+(RimInterval b) const noexcept {
        return Out(lo_ + b.lo_, hi_ + b.hi_);
    }

    /**
     * @brief Subtracts independently rounded bounds, preserving exact singleton cancellation.
     * @param b Subtrahend.
     * @return Rounded difference.
     */
    [[nodiscard]] RimInterval operator-(RimInterval b) const noexcept {
        if (lo_ == hi_ && lo_ == b.lo_ && lo_ == b.hi_ && std::isfinite(lo_)) {
            return At(0.);
        }
        return Out(lo_ - b.hi_, hi_ - b.lo_);
    }

    /**
     * @brief Multiplies two signed intervals.
     * @param b Second factor.
     * @return Enclosure of all endpoint products.
     */
    [[nodiscard]] RimInterval operator*(RimInterval b) const noexcept {
        if (b.lo_ >= 0. && std::isfinite(b.hi_)) {
            return Out(lo_ * (lo_ < 0. ? b.hi_ : b.lo_), hi_ * (hi_ > 0. ? b.hi_ : b.lo_));
        }
        const double a = lo_ * b.lo_, c = lo_ * b.hi_, d = hi_ * b.lo_, e = hi_ * b.hi_;
        if (!(std::isfinite(a) && std::isfinite(c) && std::isfinite(d) && std::isfinite(e))) {
            return {
                -std::numeric_limits<double>::infinity(), std::numeric_limits<double>::infinity()};
        }
        return Out(std::min({a, c, d, e}), std::max({a, c, d, e}));
    }

    /**
     * @brief Encloses division by a strictly positive quantity.
     * @param b Denominator.
     * @return Quotient or an unbounded interval if zero cannot be excluded.
     */
    [[nodiscard]] RimInterval operator/(RimInterval b) const noexcept {
        if (!b.Valid() || b.lo_ <= 0.) {
            return {
                -std::numeric_limits<double>::infinity(), std::numeric_limits<double>::infinity()};
        }
        return *this * Out(1. / b.hi_, 1. / b.lo_);
    }

    /**
     * @brief Intersects a known interpolation fraction with its legal range.
     * @return False for invalid or disjoint intervals.
     */
    bool Clip() noexcept {
        if (!Valid()) {
            return false;
        }
        lo_ = std::max(0., lo_);
        hi_ = std::min(1., hi_);
        return lo_ <= hi_;
    }

    /**
     * @brief Squares a component, including the minimum at zero when signs differ.
     * @return Enclosure of all squares.
     */
    [[nodiscard]] RimInterval Square() const noexcept {
        const auto a = lo_ * lo_, b = hi_ * hi_;
        return Out(lo_ <= 0. && hi_ >= 0. ? 0. : std::min(a, b), std::max(a, b));
    }
};

/**
 * @brief Weighted coordinates with separate rounding enclosures.
 */
using RimPole = std::array<RimInterval, 4>;

}

#endif
