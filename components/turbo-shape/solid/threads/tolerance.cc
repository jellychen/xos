/**
 * @file tolerance.cc
 * @brief Implements decimal and ISO preferred-number rounding.
 * @details C++20 adaptation of SolidCore thread geometry. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "tolerance.h"

#include <algorithm>
#include <cmath>

namespace XOS::TS::Solid::Threads::Detail {

/**
 * @brief Rounds a binary value to a nearest decimal grid, ties to even.
 * @param value Finite dimension.
 * @param scale Power of ten for the selected grid.
 * @return Rounded dimension.
 */
double RoundEven(double value, double scale) noexcept {
    const double scaled = std::abs(value) * scale;
    const double lower  = std::floor(scaled);
    const double delta  = std::fma(std::abs(value), scale, -(lower + .5));
    const bool   up     = delta > 0. || (delta == 0. && std::fmod(lower, 2.) != 0.);
    return std::copysign((lower + double(up)) / scale, value);
}

/**
 * @brief Moves from the nearest R40 number by a given number of steps.
 * @param base Positive tolerance in micrometres.
 * @param shift Steps added to the base index.
 * @param printed Use ISO 965 two-digit substitutions below 100.
 * @param larger Choose the larger step at the geometric midpoint.
 * @return Preferred size or zero outside supported decades.
 */
double Preferred(double base, int shift, bool printed, bool larger) noexcept {
    constexpr std::array<int, 40> r40{100, 106, 112, 118, 125, 132, 140, 150, 160, 170,
                                      180, 190, 200, 212, 224, 236, 250, 265, 280, 300,
                                      315, 335, 355, 375, 400, 425, 450, 475, 500, 530,
                                      560, 600, 630, 670, 710, 750, 800, 850, 900, 950};
    constexpr std::array<int, 40> small{100, 105, 110, 120, 125, 130, 140, 150, 160, 170,
                                        180, 190, 200, 210, 220, 240, 250, 260, 280, 300,
                                        320, 340, 360, 380, 400, 420, 450, 480, 500, 530,
                                        560, 600, 630, 670, 710, 750, 800, 850, 900, 950};
    constexpr std::array          scales{1., 10., 100., 1000., 10000., 100000., 1000000.};
    if (!(base >= 1. && base < scales.back()) || shift < -40 || shift > 40) {
        return 0.;
    }
    const auto value = [&](int step, bool show) {
        if (step < 0 || step >= int(scales.size()) * 40) {
            return 0.;
        }
        auto mantissa = (show && step < 80 ? small : r40)[step % 40];
        return mantissa * scales[step / 40] / 100.;
    };
    int low = 0, high = 240;
    while (high - low > 1) {
        int mid = (low + high) / 2;
        if (value(mid, false) <= base) {
            low = mid;
        } else {
            high = mid;
        }
    }
    const double product = value(low, false) * value(high, false);
    const bool   up      = larger ? base >= std::sqrt(product) : base * base > product;
    return value(low + int(up) + shift, printed);
}

/**
 * @brief Divides signed fixed-point units with ties going to the even integer.
 * @param n Numerator.
 * @param den Positive divisor.
 * @return Rounded quotient.
 */
std::int64_t Even(std::int64_t n, std::int64_t den) noexcept {
    const auto q = n / den, r = std::abs(n % den) * 2;
    return q + ((r > den || (r == den && q % 2 != 0)) ? (n < 0 ? -1 : 1) : 0);
}
}
