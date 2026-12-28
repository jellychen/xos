/**
 * @file phase.cc
 * @brief Computes exact dash cycles using two portable integer words.
 * @details C++20 adaptation of SolidCore planar hatching. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "phase.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>

namespace XOS::TS::Solid::Detail::Hatch {

namespace {
/**
 * @brief Arithmetic and output refusals shared by the phase operations.
 */
constexpr std::string_view kEnvelope  = "hatch phase exceeds exact arithmetic envelope";
constexpr std::string_view kParameter = "hatch phase cannot form a finite parameter enclosure";

/**
 * @brief Multiplies two unsigned words with four half-word products.
 * @param a First operand.
 * @param b Second operand.
 * @return Full-width product.
 */
Magnitude Multiply(std::uint64_t a, std::uint64_t b) noexcept {
    const std::uint64_t x = std::uint32_t(a), y = a >> 32, u = std::uint32_t(b), v = b >> 32;
    const auto low = x * u, first = y * u + (low >> 32), second = x * v + std::uint32_t(first);
    return {y * v + (first >> 32) + (second >> 32), (second << 32) | std::uint32_t(low)};
}
}

/**
 * @brief Counts significant bits, excluding leading zeros.
 * @return Zero for zero, otherwise the width.
 */
int Magnitude::Width() const noexcept {
    return high_ ? 128 - std::countl_zero(high_) : 64 - std::countl_zero(low_);
}

/**
 * @brief Aligns a magnitude at a smaller exponent.
 * @param bits Nonnegative distance.
 * @return Shifted magnitude.
 * @throws Refusal If the signed coefficient would overflow.
 */
Magnitude Magnitude::Left(int bits) const {
    Require(bits >= 0 && Width() + bits <= 127, kEnvelope);
    if (bits == 0) {
        return *this;
    }
    if (bits >= 64) {
        return {low_ << (bits - 64), 0};
    }
    return {(high_ << bits) | (low_ >> (64 - bits)), low_ << bits};
}

/**
 * @brief Drops low bits for normalization or rounding.
 * @param bits Distance from zero through 126.
 * @return Truncated quotient.
 */
Magnitude Magnitude::Right(int bits) const noexcept {
    if (bits == 0) {
        return *this;
    }
    if (bits >= 64) {
        return {0, high_ >> (bits - 64)};
    }
    return {high_ >> bits, (low_ >> bits) | (high_ << (64 - bits))};
}

/**
 * @brief Forms a nonnegative difference.
 * @param rhs Magnitude no greater than this one.
 * @return Exact difference.
 */
Magnitude Magnitude::Minus(Magnitude rhs) const noexcept {
    return {high_ - rhs.high_ - (low_ < rhs.low_), low_ - rhs.low_};
}

/**
 * @brief Removes trailing powers of two after an exact operation.
 * @param value Absolute coefficient.
 * @param power Binary exponent.
 * @param negative Sign before normalization.
 * @return Canonical representation.
 * @throws Refusal If the signed envelope is exceeded.
 */
Phase Phase::Make(Magnitude value, int power, bool negative) {
    Require(value.Width() <= 127 && power >= -1074 && power <= 1023, kEnvelope);
    if (value == Magnitude{}) {
        return {};
    }
    const int shift =
        value.low_ ? std::countr_zero(value.low_) : 64 + std::countr_zero(value.high_);
    Require(power + shift <= 1023, kEnvelope);
    Phase result;
    result.value_    = value.Right(shift);
    result.exponent_ = power + shift;
    result.negative_ = negative;
    return result;
}

/**
 * @brief Decodes a finite input without discarding subnormal bits.
 * @param value Binary64 input.
 * @param budget Shared work allowance.
 * @return Exact dyadic number.
 * @throws Refusal On invalid input or exhausted work.
 */
Phase Phase::Read(double value, Budget& budget) {
    budget.Work(2);
    Require(std::isfinite(value), "nonfinite hatch phase input");
    const auto     bits        = std::bit_cast<std::uint64_t>(value);
    const int      field       = int((bits >> 52) & 2047);
    constexpr auto hidden      = std::uint64_t{1} << 52;
    const auto     significand = (bits & (hidden - 1)) | (field ? hidden : 0);
    return Make({0, significand}, std::max(1, field) - 1075, (bits >> 63) != 0);
}

/**
 * @brief Adds or subtracts aligned dyadic values.
 * @param rhs Second operand.
 * @param budget Shared work allowance.
 * @param subtract Negate the second operand before addition.
 * @return Normalized sum.
 * @throws Refusal If the exact result exceeds the envelope.
 */
Phase Phase::Add(Phase rhs, Budget& budget, bool subtract) const {
    budget.Work(4);
    if (rhs.value_ == Magnitude{}) {
        return *this;
    }
    rhs.negative_ ^= subtract;
    if (value_ == Magnitude{}) {
        return rhs;
    }
    const int  power = std::min(exponent_, rhs.exponent_);
    const auto a = value_.Left(exponent_ - power), b = rhs.value_.Left(rhs.exponent_ - power);
    if (negative_ != rhs.negative_) {
        return a < b ? Make(b.Minus(a), power, rhs.negative_) : Make(a.Minus(b), power, negative_);
    }
    const auto lo = a.low_ + b.low_;
    return Make({a.high_ + b.high_ + (lo < a.low_), lo}, power, negative_);
}

/**
 * @brief Multiplies by an exactly representable member index.
 * @param index Signed line or cycle index.
 * @param budget Shared work allowance.
 * @return Exact product.
 * @throws Refusal On overflow or exhaustion.
 */
Phase Phase::Times(std::int64_t index, Budget& budget) const {
    budget.Work(4);
    if (!index || value_ == Magnitude{}) {
        return {};
    }
    const auto absolute =
        index < 0 ? std::uint64_t{0} - std::uint64_t(index) : std::uint64_t(index);
    const int  shift   = std::countr_zero(absolute);
    const auto odd     = absolute >> shift;
    auto       product = Multiply(value_.low_, odd);
    Require(
        product.Width() <= 127 &&
            value_.high_ <=
                ((std::numeric_limits<std::uint64_t>::max() >> 1) - product.high_) / odd,
        kEnvelope);
    product.high_ += value_.high_ * odd;
    return Make(product, exponent_ + shift, negative_ != (index < 0));
}

/**
 * @brief Computes a Euclidean floor with saturation beyond the padded index limit.
 * @param period Positive repeating period.
 * @param budget Shared work allowance.
 * @return Cycle index or an out-of-range sentinel.
 * @throws Refusal On a failed alignment or division.
 */
std::int64_t Phase::Floor(Phase period, Budget& budget) const {
    budget.Work(4);
    Require(
        !period.negative_ && period.value_ != Magnitude{}, "hatch phase divisor must be positive");
    if (value_ == Magnitude{}) {
        return 0;
    }
    const int    power    = std::min(exponent_, period.exponent_);
    auto         a        = value_.Left(exponent_ - power);
    const auto   b        = period.value_.Left(period.exponent_ - power);
    std::int64_t quotient = 0;
    if (!a.high_ && !b.high_) {
        const auto count = a.low_ / b.low_;
        quotient         = static_cast<std::int64_t>(std::min(count, std::uint64_t{1} << 54));
        a.low_ %= b.low_;
    } else {
        const int shift = a.Width() - b.Width();
        if (shift > 53) {
            return negative_ ? -(std::int64_t{1} << 54) : (std::int64_t{1} << 54);
        }
        for (int i = shift; i >= 0; --i) {
            const auto part = b.Left(i);
            if (a >= part) {
                a = a.Minus(part);
                quotient |= std::int64_t{1} << i;
            }
        }
    }
    return negative_ ? -quotient - (a != Magnitude{}) : quotient;
}

/**
 * @brief Rounds to nearest with ties to even and retains both adjacent numbers.
 * @param budget Shared work allowance.
 * @return Exact enclosure and nearest value.
 * @throws Refusal If the bounds cannot be represented.
 */
Parameter Phase::Round(Budget& budget) const {
    budget.Work(4);
    if (value_ == Magnitude{}) {
        return {
            {0., 0.},
            0.
        };
    }
    const int width = value_.Width(), leading = exponent_ + width - 1;
    Require(leading <= 1023, kParameter);
    const int  shift = std::max(0, width - 53);
    const auto head  = value_.Right(shift);
    const auto lower = std::ldexp(double(head.low_), exponent_ + shift);
    if (!shift) {
        const double exact = negative_ ? -lower : lower;
        return {
            {exact, exact},
            exact
        };
    }
    /*
     * A normalized coefficient is odd. Once a bit was discarded the exact value
     * is strictly between its two neighbours. Only a one-bit tail can be a tie.
     */
    const bool   halfway = (value_.Right(shift - 1).low_ & 1) != 0;
    const bool   up      = halfway && (shift > 1 || (head.low_ & 1) != 0);
    const double upper   = std::nextafter(lower, std::numeric_limits<double>::infinity());
    Require(std::isfinite(upper), kParameter);
    const double nearest = up ? upper : lower;
    if (negative_) {
        return {
            {-upper, -lower, true, true},
            -nearest
        };
    }
    return {
        {lower, upper, true, true},
        nearest
    };
}

}
