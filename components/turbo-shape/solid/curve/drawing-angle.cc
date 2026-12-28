/**
 * @file drawing-angle.cc
 * @brief Shares the reduced Sun msun polynomials for drawings and cones.
 * @details C++20 adaptation of SolidCore projection. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "drawing-angle.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <utility>

namespace XOS::TS::Solid {

namespace Detail {

namespace {

/**
 * @brief Leading rounded value followed by the residual.
 */
using Split = std::pair<double, double>;

/**
 * @brief Splits an addition into its rounded sum and exact roundoff.
 * @param a First addend.
 * @param b Second addend.
 * @return Leading part and remainder.
 */
Split Sum(double a, double b) noexcept {
    const double s = a + b, part = s - a;
    return {s, (a - (s - part)) + (b - part)};
}

/**
 * @brief Divides two split values without dropping the numerator residual.
 * @param top Split numerator.
 * @param base Nonzero denominator.
 * @return Leading quotient and first correction.
 */
Split Ratio(Split top, Split base) noexcept {
    const double q        = top.first / base.first;
    const double residual = std::fma(-q, base.first, top.first) + (top.second - q * base.second);
    return {q, residual / base.first};
}

/**
 * @brief Evaluates the SunPro s_atan correction in its two interleaved chains.
 * @param u Reduced argument of magnitude at most 7/16.
 * @return Arctangent minus its leading argument, including quotient error.
 */
double Correction(Split u) noexcept {
    /*
     * Exact binary coefficients keep the final branch at the arc end stable.
     */
    constexpr double terms[] = {
        0x1.555555555550dp-2,
        -0x1.999999998ebc4p-3,
        0x1.24924920083ffp-3,
        -0x1.c71c6fe231671p-4,
        0x1.745cdc54c206ep-4,
        -0x1.3b0f2af749a6dp-4,
        0x1.10d66a0d03d51p-4,
        -0x1.dde2d52defd9ap-5,
        0x1.97b4b24760debp-5,
        -0x1.2b4442c6a6c2fp-5,
        0x1.0ad3ae322da11p-6};
    const double z = u.first * u.first, w = z * z;
    double       even = terms[10], odd = terms[9];
    for (int i = 8; i >= 2; i -= 2) {
        even = terms[i] + w * even;
        odd  = terms[i - 1] + w * odd;
    }
    even = terms[0] + w * even;
    return -(u.first * (z * even + w * odd)) + u.second / (1. + z);
}

/**
 * @brief Reduces the positive unit slope about zero, one half or one.
 * @param slope Quotient in the first octant.
 * @return Split angle before quadrant reflection.
 */
Split Inclination(Split slope) noexcept {
    const auto [x, tail] = slope;
    if (x < .4375) {
        return {x, Correction(slope)};
    }

    /*
     * Apply the angle subtraction identity before evaluating the tail.
     * Keep the low part of the constant separate through cancellation.
     */
    const bool  half        = x < .6875;
    const Split anchor      = half ? Split{0x1.dac670561bb4fp-2, 0x1.a2b7f222f65e2p-56}
                                   : Split{std::numbers::pi / 4., 0x1.1a62633145c07p-55};
    Split       denominator = Sum(half ? 2. : 1., x);
    denominator.second += tail;
    const Split reduced =
        Ratio(half ? Split{2. * x - 1., 2. * tail} : Split{x - 1., tail}, denominator);
    auto angle = Sum(anchor.first, reduced.first);
    angle.second += anchor.second + Correction(reduced);
    return angle;
}

}

/**
 * @brief Converts a DXF bulge to its signed circular sweep.
 * @param bulge Signed tangent of the quarter sweep with magnitude at most one.
 * @return Sweep in radians.
 */
double DrawingSweep(double bulge) noexcept {
    const double a = std::abs(bulge);
    if (a < .4375) {
        return 4. * (bulge + Correction({bulge, 0.}));
    }
    const bool   half    = a < .6875;
    const double reduced = half ? (2. * a - 1.) / (2. + a) : (a - 1.) / (a + 1.);
    const double head    = half ? 0x1.dac670561bb4fp-2 : std::numbers::pi * .25;
    const double tail    = half ? 0x1.a2b7f222f65e2p-56 : 0x1.1a62633145c07p-55;
    const double angle   = head + ((Correction({reduced, 0.}) + tail) + reduced);
    return std::copysign(4. * angle, bulge);
}

/**
 * @brief Restores the original quadrant before the final rounding.
 * @param v Planar direction.
 * @return Principal angle in radians, preserving signed axes.
 */
double DrawingAngle(glm::dvec2 v) noexcept {
    const double x = std::abs(v.x), y = std::abs(v.y);
    if (!std::isfinite(x) || !std::isfinite(y) || x == 0. || y == 0.) {
        return std::atan2(v.y, v.x);
    }
    const double large = std::max(x, y), small = std::min(x, y);
    const int    exponent = std::ilogb(large);
    if (exponent - std::ilogb(small) > 60) {
        return std::atan2(v.y, v.x);
    }

    const double factor = std::ldexp(1., std::clamp(-exponent, -1022, 1023));
    auto         angle  = Inclination(Ratio({small * factor, 0.}, {large * factor, 0.}));
    if (y > x || v.x < 0.) {
        const double unit      = y > x ? .5 : 1.;
        const double sign      = y > x && v.x < 0. ? 1. : -1.;
        auto         reflected = Sum(unit * std::numbers::pi, sign * angle.first);
        reflected.second += unit * 0x1.1a62633145c07p-53 + sign * angle.second;
        angle = reflected;
    }
    return std::copysign(angle.first + angle.second, v.y);
}

/**
 * @brief Evaluates a planar length with split squares in descending magnitude.
 * @param point Finite displacement.
 * @return Euclidean length after exponent rescaling.
 */
double DrawingLength(glm::dvec2 point) noexcept {
    double x = std::abs(point.x), y = std::abs(point.y);
    if (y > x) {
        std::swap(x, y);
    }
    if (!std::isfinite(x) || !std::isfinite(y) || y == 0.) {
        return std::hypot(x, y);
    }
    const int high = std::ilogb(x), low = std::ilogb(y);
    if (high - low > 64) {
        return x + y;
    }
    const int  power  = high > 510 ? -700 : low < -450 ? 700 : 0;
    const auto square = [](double v) {
        const double split = v * 134217729., head = (v - split) + split, tail = v - head;
        const double product = v * v;
        return Split{product, ((head * head - product) + 2. * head * tail) + tail * tail};
    };
    const auto [a, b] = square(std::ldexp(x, power));
    const auto [c, d] = square(std::ldexp(y, power));
    return std::ldexp(std::sqrt(((d + b) + c) + a), -power);
}

/**
 * @brief Evaluates the tangent on the standard reduced circular interval.
 * @param radians Angle in radians.
 * @return Signed tangent.
 */
double DrawingTangent(double radians) noexcept {
    const double a = std::abs(radians);
    if (!(a <= std::numbers::pi / 4.)) {
        return std::tan(radians);
    }
    /*
     * Sun msun reduced tangent, with separate odd and even Horner chains.
     * A bulge uses one quarter of a sweep of at most half a turn.
     */
    constexpr std::array kCoefficients{
        0x1.5555555555563p-2,
        0x1.111111110fe7ap-3,
        0x1.ba1ba1bb341fep-5,
        0x1.664f48406d637p-6,
        0x1.226e3e96e8493p-7,
        0x1.d6d22c9560328p-9,
        0x1.7dbc8fee08315p-10,
        0x1.344d8f2f26501p-11,
        0x1.026f71a8d1068p-12,
        0x1.47e88a03792a6p-14,
        0x1.2b80f32f0a7e9p-14,
        -0x1.375cbdb605373p-16,
        0x1.b2a7074bf7ad4p-16};
    const bool   reflect = a >= 0x1.59428p-1;
    const double x       = reflect ? (std::numbers::pi / 4. - a) + 0x1.1a62633145c07p-55 : a;
    const auto   z = x * x, w = z * z, v = z * x;
    double       odd = kCoefficients[11], even = kCoefficients[12];
    for (int i = 9; i > 0; i -= 2) {
        odd  = kCoefficients[i] + w * odd;
        even = kCoefficients[i + 1] + w * even;
    }
    const auto rest = z * (v * (odd + z * even)) + v * kCoefficients[0];
    const auto t    = x + rest;
    return std::copysign(reflect ? 1. - 2. * (x + (rest - t * t / (t + 1.))) : t, radians);
}

/**
 * @brief Evaluates the direction of a signed drawing angle.
 * @param angle Angle in radians, with deterministic reduction through one million radians.
 * @return Cosine and sine, in that order.
 */
glm::dvec2 DrawingDirection(double angle) noexcept {
    const double a = std::abs(angle);
    if (a < 0x1p-27) {
        return {1., angle};
    }
    if (!(a <= 1.e6)) {
        return {std::cos(angle), std::sin(angle)};
    }

    constexpr std::array head{0x1.921fb544p+0, 0x1.0b4611a6p-34, 0x1.3198a2ep-69};
    constexpr std::array tail{0x1.0b4611a626331p-34, 0x1.3198a2e037073p-69, 0x1.b839a252049c1p-104};
    /* msun uses the high word at each odd multiple of pi/4, including ties. */
    const auto           highWord = static_cast<unsigned>(std::bit_cast<std::uint64_t>(a) >> 32);
    constexpr std::array upper{0x3fe921fbu, 0x4002d97cu, 0x400f6a7au, 0x4015fdbcu, 0x401c463bu};
    constexpr std::array centers{0u, 0x3ff921fbu, 0x400921fbu, 0x4012d97cu, 0x401921fbu};
    unsigned             turns = 0;
    while (turns < upper.size() && highWord > upper[turns]) {
        ++turns;
    }
    if (turns == upper.size()) {
        turns = static_cast<unsigned>(std::nearbyint(a * (2. / std::numbers::pi)));
    }
    double remainder = a - turns * head[0], offset = turns * tail[0];
    if (turns >= centers.size() || highWord == centers[turns]) {
        const int exponent = int(highWord >> 20) - 1023;
        for (unsigned i = 1; i < head.size(); ++i) {
            if (std::abs(remainder - offset) >= std::ldexp(1., exponent - (i == 1 ? 16 : 49))) {
                break;
            }
            const auto before = remainder;
            remainder -= turns * head[i];
            offset = turns * tail[i] - ((before - remainder) - turns * head[i]);
        }
    }
    const auto           x = remainder - offset, y = (remainder - x) - offset;
    constexpr std::array c{
        0x1.555555555554cp-5,
        -0x1.6c16c16c15177p-10,
        0x1.a01a019cb159p-16,
        -0x1.27e4f809c52adp-22,
        0x1.1ee9ebdb4b1c4p-29,
        -0x1.8fae9be8838d4p-37};
    constexpr std::array s{
        -0x1.5555555555549p-3,
        0x1.111111110f8a6p-7,
        -0x1.a01a019c161d5p-13,
        0x1.71de357b1fe7dp-19,
        -0x1.ae5e68a2b9cebp-26,
        0x1.5d93a5acfd57cp-33};
    const auto z = x * x, q = z * z, cube = x * z;
    const auto low = c[0] + z * (c[1] + z * c[2]), high = c[3] + z * (c[4] + z * c[5]);
    const auto leading    = 1. - .5 * z;
    const auto correction = (1. - leading) - .5 * z;
    const auto cosine     = leading + (correction + (z * (z * low + q * q * high) - x * y));
    const auto r          = s[1] + z * (s[2] + z * s[3]) + z * q * (s[4] + z * s[5]);
    const auto sine =
        turns == 0 ? x + cube * (s[0] + z * r) : x - ((z * (.5 * y - cube * r) - y) - cube * s[0]);
    const double sign = angle < 0. ? -1. : 1.;
    switch (turns % 4) {
    case 1:  return {-sine, sign * cosine};
    case 2:  return {-cosine, -sign * sine};
    case 3:  return {sine, -sign * cosine};
    default: return {cosine, sign * sine};
    }
}

}

}
