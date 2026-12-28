/**
 * @file binary16.h
 * @brief Round and decode binary16 values when packing host resources.
 */

#ifndef PARALLIX_CORE_BINARY16_H
#define PARALLIX_CORE_BINARY16_H

#include <cmath>
#include <cstdint>
#include <limits>

namespace XOS::Parallix::Detail {

/**
 * @brief Round integral storage channels independently of the caller's rounding mode.
 * @param value Finite average in the original channel domain.
 * @return Nearest integer with ties rounded to even.
 */
inline double RoundEven(double value) {
    const auto lower = std::floor(value);
    const auto part  = value - lower;
    return lower + (part > 0.5 || (part == 0.5 && std::fmod(lower, 2.0) != 0));
}

/**
 * @brief Decode a binary16 payload for host-side resource construction.
 * @param bits Raw half-precision channel.
 * @return Exact double value for finite inputs.
 */
inline double DecodeHalf(std::uint32_t bits) {
    const auto exponent = (bits >> 10) & 31u;
    const auto mantissa = bits & 1023u;
    double     value    = 0;
    if (exponent == 31) {
        value = mantissa ? std::numeric_limits<double>::quiet_NaN()
                         : std::numeric_limits<double>::infinity();
    } else if (exponent) {
        value = std::ldexp(double(1024 + mantissa), int(exponent) - 25);
    } else {
        value = std::ldexp(double(mantissa), -24);
    }
    return bits & 32768u ? -value : value;
}

/**
 * @brief Encode a binary16 channel with one rounding step.
 * @param value Floating input, saturated to infinity beyond the binary16 range.
 * @return Half-precision bits.
 */
inline std::uint32_t EncodeHalf(double value) {
    const auto sign = std::signbit(value) ? 32768u : 0u;
    if (!std::isfinite(value)) {
        return sign | (std::isnan(value) ? 0x7e00u : 0x7c00u);
    }
    const auto magnitude = std::abs(value);
    if (magnitude >= 65520.0) {
        return sign | 0x7c00u;
    }
    if (magnitude < 0x1p-14) {
        return sign | std::uint32_t(RoundEven(std::ldexp(magnitude, 24)));
    }
    const auto exponent    = std::ilogb(magnitude);
    const auto significand = std::uint32_t(RoundEven(std::ldexp(magnitude, 10 - exponent)));
    return sign | (std::uint32_t(exponent + 14) * 1024 + significand);
}

}  // namespace XOS::Parallix::Detail

#endif
