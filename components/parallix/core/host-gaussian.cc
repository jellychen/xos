/**
 * @file host-gaussian.cc
 * @brief Invert the error functions with the CPU reference's binary64 rational approximation.
 * @details Adapted for Parallix from Warp 1.20.1 native/crt.h, including the Cephes ndtri
 * coefficients. The regions share one evaluator with explicit monic denominators.
 * Copyright (c) 2022 NVIDIA CORPORATION & AFFILIATES. All rights reserved.
 * SPDX-License-Identifier: Apache-2.0. See ../licenses/warp-license.md.
 * Cephes ndtri and polevl, https://www.netlib.org/cephes/
 * Copyright (c) 1984 by Stephen L. Moshier. All rights reserved.
 */

#include "host-gaussian.h"

#include <array>
#include <cmath>
#include <limits>
#include <numbers>

namespace XOS::Parallix::Detail {
namespace {

/**
 * @brief Twice exp(-2), the first tail boundary in complementary probability.
 */
constexpr double kTailLimit = 2.0 * 0.13533528323661269189;

/**
 * @brief Numerator coefficients for the central interval, highest degree first.
 */
constexpr std::array kCentralNumerator{
    -0x1.dfb4f0e5e142dp+5,
    0x1.880119ea1edd9p+6,
    -0x1.c56908806dbbap+5,
    0x1.bdcce3bd7c1fdp+3,
    -0x1.3d39f8ef6ca7ep+0};

/**
 * @brief Denominator coefficients for the central interval, highest degree first.
 */
constexpr std::array kCentralDenominator{
    1.0,
    0x1.f4595d22074f9p+0,
    0x1.2b4828417e5b6p+2,
    0x1.5970e350b81d4p+6,
    -0x1.c2ece56c2365fp+7,
    0x1.90853a8e9cbffp+7,
    -0x1.48261e78db7d9p+6,
    0x1.fcfadc1047563p+3,
    -0x1.2eedcfabfcdd5p+0};

/**
 * @brief Numerator coefficients for the tail interval, highest degree first.
 */
constexpr std::array kTailNumerator{
    0x1.038c79a3c8edbp+2,
    0x1.f866d92d57982p+4,
    0x1.c94d742a67fbfp+5,
    0x1.60a4e10ee1ba9p+5,
    0x1.d5eb293ff463ep+3,
    0x1.17e397a6cbfa1p+1,
    -0x1.1f3e9448d9677p-3,
    -0x1.1f115ee6341c7p-5,
    -0x1.c18de6ccbe78fp-11};

/**
 * @brief Denominator coefficients for the tail interval, highest degree first.
 */
constexpr std::array kTailDenominator{
    1.0,
    0x1.f8f5aa13bd41bp+3,
    0x1.6b20489ee296fp+5,
    0x1.4a89a228c461cp+5,
    0x1.e15c79d87d845p+3,
    0x1.40985a83cba20p+1,
    -0x1.2330ccddb0232p-3,
    -0x1.37f4e456db31dp-5,
    -0x1.e94bf797d061ep-11};

/**
 * @brief Numerator coefficients for the far interval, highest degree first.
 */
constexpr std::array kFarNumerator{
    0x1.9e6e8e793d574p+1,
    0x1.ba931c327780bp+2,
    0x1.f82aef32bb0acp+1,
    0x1.5541c18e79a0cp+0,
    0x1.9ca45f35e2651p-3,
    0x1.956509069354dp-7,
    0x1.3c3b2e8ce1812p-12,
    0x1.64c294c0c2234p-19,
    0x1.accac30588ff9p-28};

/**
 * @brief Denominator coefficients for the far interval, highest degree first.
 */
constexpr std::array kFarDenominator{
    1.0,
    0x1.818da568be828p+2,
    0x1.d704daad23816p+1,
    0x1.608472aaf6200p+0,
    0x1.bada75fd63c9bp-3,
    0x1.b7c27adb6c78bp-7,
    0x1.57f2b65ff2903p-12,
    0x1.8438cf3f6ccf7p-19,
    0x1.d29e5b8766b3dp-28};

/**
 * @brief Evaluate a rational correction with separate rounding at every multiply and add.
 * @tparam N Numerator coefficient count including the leading coefficient.
 * @param x Squared central coordinate or reciprocal tail coordinate.
 * @param p Numerator coefficients.
 * @param q Monic denominator coefficients.
 * @return The product of x and the numerator divided by the denominator.
 */
template <std::size_t N>
double
Correction(double x, const std::array<double, N>& p, const std::array<double, 9>& q) noexcept {
    /*
     * The first denominator step is x plus the next coefficient. The
     * leading one is exact. Keep the two Horner chains independent.
     */
    double top = p.front(), bottom = x + q[1];
    for (std::size_t i = 1; i < p.size(); ++i) {
        top = top * x + p[i];
    }
    for (std::size_t i = 2; i < q.size(); ++i) {
        bottom = bottom * x + q[i];
    }
    return x * top / bottom;
}

}  // namespace

/**
 * @brief Compute a binary64 inverse error function without losing small tail probabilities.
 * @param x Argument in [-1,1] for erf or [0,2] for erfc.
 * @param complement Select erfc instead of erf.
 * @return A signed quantile, infinity at a boundary or a quiet NaN outside the domain.
 */
double HostInverseError64(double x, bool complement) noexcept {
    /*
     * Test the original probability before subtraction. This also ensures
     * a signaling NaN produces the same canonical result on all CPU paths.
     */
    const double lower = complement ? 0.0 : -1.0, upper = complement ? 2.0 : 1.0;
    if (!(lower <= x && x <= upper)) {
        return std::numeric_limits<double>::quiet_NaN();
    }
    if (x == lower || x == upper) {
        return (complement == (x == lower)) ? std::numeric_limits<double>::infinity()
                                            : -std::numeric_limits<double>::infinity();
    }

    /*
     * At the center the order of the scale and the rational correction
     * differs between the two functions. In particular, multiply by x
     * last for erf so that tiny inputs and negative zero survive.
     */
    const bool central =
        complement ? x >= kTailLimit && x <= 2.0 - kTailLimit : std::abs(x) < 1.0 - kTailLimit;
    constexpr double kInvRootTwo = 0.70710678118654752440;
    if (central) {
        const double     t     = 0.5 * (complement ? 1.0 - x : x);
        const double     ratio = 1.0 + Correction(t * t, kCentralNumerator, kCentralDenominator);
        constexpr double kRootTwoPi = 2.50662827463100050242;
        return complement ? t * (kRootTwoPi * kInvRootTwo) * ratio
                          : x * (0.88622692545275801365 * ratio);
    }

    /*
     * Work with twice the smaller tail. Taking the logarithm before
     * halving avoids rounding the smallest subnormals to zero.
     */
    const bool   negative   = complement ? x > 1.0 : x < 0.0;
    const double tail       = complement ? (negative ? 2.0 - x : x) : 1.0 - std::abs(x);
    const double logTail    = tail < 2.0 * std::numeric_limits<double>::min()
                                  ? std::log(tail) - std::numbers::ln2
                                  : std::log(0.5 * tail);
    const double radius     = std::sqrt(-2.0 * logTail);
    const double leading    = radius - std::log(radius) / radius;
    const double adjustment = radius < 8.0
                                  ? Correction(1.0 / radius, kTailNumerator, kTailDenominator)
                                  : Correction(1.0 / radius, kFarNumerator, kFarDenominator);
    return std::copysign((leading - adjustment) * kInvRootTwo, negative ? -1.0 : 1.0);
}

/**
 * @brief Invert erf or erfc in binary64 and round the final estimate to binary32.
 * @param x Probability in [-1,1] for erf or [0,2] for erfc.
 * @param complement Select the complementary error function.
 * @return Binary32 estimate, signed infinity at an endpoint or NaN outside the domain.
 */
float HostInverseError(float x, bool complement) noexcept {
    return static_cast<float>(HostInverseError64(x, complement));
}

}  // namespace XOS::Parallix::Detail
