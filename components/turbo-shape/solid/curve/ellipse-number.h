/**
 * @file ellipse-number.h
 * @brief Bounds residuals of angle conversion and conic recognition.
 * @details C++20 adaptation of SolidCore path conversion. See solid/NOTICE.
 */

#ifndef TS_SOLID_CURVE_ELLIPSE_NUMBER_H
#define TS_SOLID_CURVE_ELLIPSE_NUMBER_H

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Two-term expansion with an absolute error radius. Invalid arithmetic fails certification.
 */
struct EllipseNumber {
    /**
     * @brief Leading value, low term and conservative nonnegative remainder.
     */
    double high_, low_ = 0., error_ = 0.;

    /**
     * @brief Advances a bound toward positive infinity.
     * @param x Bound to expand.
     * @return Upper neighbour.
     */
    static double Up(double x) noexcept {
        return std::nextafter(x, std::numeric_limits<double>::infinity());
    }

    /**
     * @brief Adds two nonnegative bounds.
     * @param x First bound.
     * @param y Second bound.
     * @return Outward sum with exact zero handling.
     */
    static double Add(double x, double y) noexcept {
        return x == 0. || y == 0. ? x + y : Up(x + y);
    }

    /**
     * @brief Multiplies two nonnegative bounds.
     * @param x First bound.
     * @param y Second bound.
     * @return Outward product.
     */
    static double Scale(double x, double y) noexcept {
        return x == 0. || y == 0. ? 0. : Up(x * y);
    }

    /**
     * @brief Bounds a single correctly rounded operation.
     * @param x Rounded result.
     * @return Radius of its rounding cell.
     */
    static double Radius(double x) noexcept {
        x = std::abs(x);
        return std::max((Up(x) - x) * .5, std::numeric_limits<double>::denorm_min());
    }

    /**
     * @brief Splits a sum without assuming an order of magnitudes.
     * @param x First operand.
     * @param y Second operand.
     * @return Leading term and exact addition residual.
     */
    static std::pair<double, double> Split(double x, double y) noexcept {
        const double sum = x + y, tail = sum - x;
        return {sum, (x - (sum - tail)) + (y - tail)};
    }

    /**
     * @brief Tests both components and the radius.
     * @return True for a usable expansion.
     */
    bool Valid() const noexcept {
        return std::isfinite(high_) && std::isfinite(low_) && std::isfinite(error_) && error_ >= 0.;
    }

    /**
     * @brief Adds expansions in decreasing significance.
     * @param b Other expansion.
     * @return Renormalized sum with discarded terms bounded.
     */
    EllipseNumber operator+(const EllipseNumber& b) const noexcept {
        const auto [s, e]   = Split(high_, b.high_);
        const auto [t, f]   = Split(low_, b.low_);
        const auto [u, g]   = Split(e, t);
        const auto [v, k]   = Split(s, u);
        const auto [w, r]   = Split(k, g);
        const auto [z, q]   = Split(w, f);
        const auto [hi, lo] = Split(v, z);
        return {hi, lo, Add(Add(error_, b.error_), Add(std::abs(r), std::abs(q)))};
    }

    /**
     * @brief Subtracts an expansion while retaining both errors.
     * @param b Subtrahend.
     * @return Bounded difference.
     */
    EllipseNumber operator-(const EllipseNumber& b) const noexcept {
        return *this + EllipseNumber{-b.high_, -b.low_, b.error_};
    }

    /**
     * @brief Multiplies four component pairs, recovering each product residual by FMA.
     * @param b Other factor.
     * @return Bounded product.
     */
    EllipseNumber operator*(const EllipseNumber& b) const noexcept {
        EllipseNumber result{};
        for (double x : {high_, low_}) {
            for (double y : {b.high_, b.low_}) {
                const double p = x * y, e = std::fma(x, y, -p);
                const auto [hi, lo] = Split(p, e);
                result              = result + EllipseNumber{hi, lo, Radius(e)};
            }
        }
        const double aSize  = Add(std::abs(high_), std::abs(low_)),
                     bSize  = Add(std::abs(b.high_), std::abs(b.low_));
        const double linear = Add(Scale(aSize, b.error_), Scale(bSize, error_));
        result.error_       = Add(result.error_, Add(linear, Scale(error_, b.error_)));
        return result;
    }

    /**
     * @brief Calculates the largest possible magnitude.
     * @return Absolute upper bound.
     */
    double Bound() const noexcept {
        return Add(Add(std::abs(high_), std::abs(low_)), error_);
    }

    /**
     * @brief Computes a lower bound on the modulus.
     * @return Positive only if separated from zero.
     */
    double Lower() const noexcept {
        return -Up(Up(-std::abs(high_) + std::abs(low_)) + error_);
    }

    /**
     * @brief Determines the sign without guessing inside the error interval.
     * @return Signed unit, exact zero, or two for an unresolved sign.
     */
    int Sign() const noexcept {
        if (!Valid() || !(Lower() > 0.)) {
            return Bound() == 0. ? 0 : 2;
        }
        return high_ > 0. ? 1 : -1;
    }

    /**
     * @brief Corrects a quotient using the residual of its first approximation.
     * @param b Divisor separated from zero.
     * @return Bounded quotient or invalid expansion.
     */
    EllipseNumber operator/(const EllipseNumber& b) const noexcept {
        if (!(b.Lower() > 0.) || !b.Valid()) {
            return {NAN};
        }
        const EllipseNumber rough{high_ / b.high_};
        const auto          residual = *this - rough * b;
        const auto [hi, lo] = Split(rough.high_, (residual.high_ + residual.low_) / b.high_);
        return {hi, lo, Up((*this - EllipseNumber{hi, lo} * b).Bound() / b.Lower())};
    }

    /**
     * @brief Refines a strictly positive square root.
     * @return Bounded root or invalid expansion.
     */
    EllipseNumber Root() const noexcept {
        if (Sign() != 1) {
            return {NAN};
        }
        const EllipseNumber seed{std::sqrt(high_ + low_)};
        const auto          r = *this - seed * seed;
        const auto [hi, lo]   = Split(seed.high_, (r.high_ + r.low_) / (2. * seed.high_));
        const EllipseNumber root{hi, lo};
        if (root.Sign() != 1) {
            return {NAN};
        }
        return {hi, lo, Up((*this - root * root).Bound() / root.Lower())};
    }

    /**
     * @brief Halves an exact sum with no loss of a subnormal tail.
     * @return Exact half or invalid expansion.
     */
    EllipseNumber Half() const noexcept {
        if (error_ != 0. || high_ * .5 * 2. != high_ || low_ * .5 * 2. != low_) {
            return {NAN};
        }
        const auto [hi, lo] = Split(high_ * .5, low_ * .5);
        return {hi, lo};
    }

    /**
     * @brief Certifies the absolute error budget.
     * @param limit Nonnegative finite tolerance.
     * @return True only for an enclosed interval.
     */
    bool Fits(double limit) const noexcept {
        return Valid() && std::isfinite(limit) && Bound() <= limit;
    }

    /**
     * @brief Tests strict containment between adjacent rounding midpoints.
     * @param value Proposed rounded result.
     * @return True when both midpoints are excluded.
     */
    bool RoundsTo(double value) const noexcept {
        const EllipseNumber target{value};
        const auto          lower = (target + EllipseNumber{-Up(-value)}).Half();
        const auto          upper = (target + EllipseNumber{Up(value)}).Half();
        return (*this - lower).Sign() == 1 && (upper - *this).Sign() == 1;
    }
};

}

#endif
