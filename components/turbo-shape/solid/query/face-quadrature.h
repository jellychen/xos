/**
 * @file face-quadrature.h
 * @brief Integrates groups of face moments with a shared adaptive Cash-Karp step.
 * @details Adapted from NVIDIA USD BRep SmIntegrator.cpp. See solid/NOTICE.
 */

#ifndef TS_SOLID_QUERY_FACE_QUADRATURE_H
#define TS_SOLID_QUERY_FACE_QUADRATURE_H

#include <algorithm>
#include <cmath>
#include <optional>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Tests the scaled limit on integration progress.
 * @param a First abscissa.
 * @param b Second abscissa.
 * @return True for indistinguishable coordinates.
 */
inline bool SameAbscissa(double a, double b) noexcept {
    return std::abs(a - b) <= 1.e-12 * (1. + std::max(std::abs(a), std::abs(b)));
}

/**
 * @brief Advances a fixed number of components with the same error controller.
 * @details The face derivatives depend only on the abscissa. The unused intermediate
 * solution vectors of the general ODE do not need to be stored.
 * The accepted endpoint is also the first sample of the next step.
 * @tparam N Maximum number of active integrals.
 * @tparam Values Fixed-size component vector.
 * @param a First parameter.
 * @param b Last parameter.
 * @param divisor Initial step divisor.
 * @param accuracy Relative tolerance for this integration.
 * @param floor Componentwise error scale minima.
 * @param sample Function of the parameter alone.
 * @param active Number of leading components used by the requested property groups.
 * @return Integrated values, absent if a step cannot advance or a sample failed.
 */
template <std::size_t N, class Values>
std::optional<Values> IntegrateFaceSpan(
    double        a,
    double        b,
    double        divisor,
    double        accuracy,
    const Values& floor,
    const auto&   sample,
    std::size_t   active = N) {
    constexpr double c1 = 37. / 378., c3 = 250. / 621., c4 = 125. / 594., c6 = 512. / 1771.;
    constexpr double d1 = c1 - 2825. / 27648., d3 = c3 - 18575. / 48384., d4 = c4 - 13525. / 55296.,
                     d5 = -277. / 14336., d6 = c6 - .25;
    Values total{}, scale{};
    double x = a, h = (b - a) / divisor;
    if (active == 0 || active > N || SameAbscissa(a, b) || SameAbscissa(h, 1.e-12)) {
        return {};
    }

    auto first = sample(x);
    if (!first) {
        return {};
    }
    for (unsigned step = 0; step < 10000; ++step) {
        for (std::size_t j = 0; j < active; ++j) {
            scale[j] = std::max(
                {floor[j], 1.e-12, std::abs(total[j]) + std::abs((*first)[j] * h) + 1.e-24});
        }
        if ((x + h - b) * (x + h - a) > 0.) {
            h = b - x;
        }
        double ratio;
        for (;;) {
            const auto second = sample(x + .2 * h), third = sample(x + .3 * h),
                       fourth = sample(x + .6 * h), fifth = sample(x + h),
                       sixth = sample(x + .875 * h);
            if (!second || !third || !fourth || !fifth || !sixth) {
                return {};
            }
            ratio = 0.;
            for (std::size_t j = 0; j < active; ++j) {
                const double error = h * (d1 * (*first)[j] + d3 * (*third)[j] + d4 * (*fourth)[j] +
                                          d5 * (*fifth)[j] + d6 * (*sixth)[j]);
                if (!std::isfinite(error)) {
                    return {};
                }
                ratio = std::max(ratio, std::abs(error / scale[j]));
            }
            if (accuracy <= ratio * 1.e-12) {
                return {};
            }
            ratio /= accuracy;
            if (ratio <= 1.) {
                for (std::size_t j = 0; j < active; ++j) {
                    total[j] += h * (c1 * (*first)[j] + c3 * (*third)[j] + c4 * (*fourth)[j] +
                                     c6 * (*sixth)[j]);
                }
                first = fifth;
                break;
            }
            const double next = .9 * h * std::pow(ratio, -.25);
            h                 = h >= 0. ? std::max(next, .1 * h) : std::min(next, .1 * h);
            if (SameAbscissa(x + h, x)) {
                return {};
            }
        }
        x += h;
        if ((x - b) * (b - a) >= 0.) {
            return total;
        }
        h = ratio > 1.89e-4 ? .9 * h * std::pow(ratio, -.2) : 5. * h;
        if (h == 0.) {
            return {};
        }
    }
    return {};
}

}

#endif
