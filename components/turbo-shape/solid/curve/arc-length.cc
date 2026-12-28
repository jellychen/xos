/**
 * @file arc-length.cc
 * @brief Partitions rational spans and integrates speed using the active SMLib ODE path.
 * @details C++20 adaptation of NVIDIA USD BRep v1.0.1 SMLib. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "measure.h"

#include "curve-partition.h"

#include <glm/geometric.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <new>

namespace XOS::TS::Solid {

namespace {

/**
 * @brief Unscaled SMLib numerical zero for intervals and projected lengths.
 */
constexpr double kZero = 1.e-12;

/**
 * @brief Applies the scaled zero check used for integration progress.
 * @param a First abscissa.
 * @param b Second abscissa.
 * @return True for numerically coincident abscissas.
 */
bool Coincident(double a, double b) noexcept {
    return std::abs(a - b) <= kZero * (1. + std::max(std::abs(a), std::abs(b)));
}

/**
 * @brief Integrates one cache leaf with the scalar Cash–Karp pair and SMLib step control.
 * @param curve Original spline used at all stages, including upper knot limits.
 * @param interval Leaf parameter bounds.
 * @param accuracy Relative error budget assigned to this leaf.
 * @return Integrated speed or no value when SmIntegrator would discard the leaf.
 */
std::optional<double> Integrate(const Curve& curve, glm::dvec2 interval, double accuracy) noexcept {
    const double a = interval.x, b = interval.y, width = b - a;
    double       h = width / 10.;
    // The native coincident-interval branch succeeds without starting the ODE.
    if (width < kZero || Coincident(a, b) || Coincident(h, kZero)) {
        return 0.;
    }
    /*
     * The scalar right hand side depends only on the native parameter. Stage values
     * of the integral do not enter the speed, but the six evaluations stay ordered.
     */
    const auto speed = [&](double t) {
        const auto row = curve.Jet(t, 1);
        return row ? glm::length((*row)[1]) : std::numeric_limits<double>::quiet_NaN();
    };

    /*
     * Cash–Karp fifth-order weights and their differences from the embedded rule.
     */
    constexpr double kC1 = 37. / 378., kC3 = 250. / 621., kC4 = 125. / 594., kC6 = 512. / 1771.;
    constexpr double kD1 = kC1 - 2825. / 27648., kD3 = kC3 - 18575. / 48384.,
                     kD4 = kC4 - 13525. / 55296., kD5 = -277. / 14336., kD6 = kC6 - .25;

    /*
     * x advances along the leaf and y accumulates physical length. SMLib evaluates
     * the error scale before truncating the trial step at the far end.
     */
    double x = a, y = 0.;
    for (unsigned step = 0; step < 10000; ++step) {
        const double first = speed(x);
        const double scale = std::max(kZero, std::abs(y) + std::abs(first * h) + 1.e-24);
        if ((x + h - b) * (x + h - a) > 0.) {
            h = b - x;
        }

        /*
         * Rejected trials reduce the step without advancing either state variable.
         */
        double ratio;
        for (;;) {
            const double second = speed(x + .2 * h);
            const double third  = speed(x + .3 * h);
            const double fourth = speed(x + .6 * h);
            const double fifth  = speed(x + h);
            const double sixth  = speed(x + .875 * h);
            const double estimate =
                y + h * (kC1 * first + kC3 * third + kC4 * fourth + kC6 * sixth);
            const double error =
                h * (kD1 * first + kD3 * third + kD4 * fourth + kD5 * fifth + kD6 * sixth);
            ratio = std::abs(error / scale);
            if (!std::isfinite(second) || !std::isfinite(ratio) || accuracy <= ratio * kZero) {
                return {};
            }
            ratio /= accuracy;
            if (ratio <= 1.) {
                y = estimate;
                break;
            }
            h = std::max(.9 * h * std::pow(ratio, -.25), .1 * h);
            if (Coincident(x + h, x)) {
                return {};
            }
        }
        x += h;
        if ((x - b) * width >= 0.) {
            return y;
        }
        h = ratio > 1.89e-4 ? .9 * h * std::pow(ratio, -.2) : 5. * h;
        if (h <= width / 100000000.) {
            return {};
        }
    }
    return {};
}

/**
 * @brief Retries a failed ODE leaf with the same quadrature on its clamped spline.
 * @details Clamping gives the final stage the derivative from within this leaf.
 * Reversal also lets integration start away from a stationary first pole.
 * @param curve Original spline.
 * @param interval One cache leaf contained in a knot span.
 * @param accuracy Unchanged share of the relative error budget.
 * @return Length or no value when neither direction converges.
 */
std::optional<double> RetryLeaf(const Curve& curve, glm::dvec2 interval, double accuracy) {
    const auto part = curve.Segment(interval.x, interval.y);
    if (!part) {
        return {};
    }
    if (const auto length = Integrate(*part, interval, accuracy)) {
        return length;
    }
    const auto reversed = part->ReversedChecked();
    if (!reversed) {
        return {};
    }
    return Integrate(*reversed, reversed->Space().Range(), accuracy);
}

}

/**
 * @brief Measures a spatial spline using the SmCurve length cache and ODE integrator.
 * @param curve Spatial spline borrowed for this call.
 * @param range Optional ordered limits within the native domain.
 * @param accuracy Positive integration budget shared by the cache leaves.
 * @return Measured length or no value for invalid limits, controls or storage failure.
 */
std::optional<double>
ArcLength(const Curve& curve, std::optional<glm::dvec2> range, double accuracy) noexcept {
    const auto domain = curve.Space().Range(), limits = range.value_or(domain);
    if (!(domain.x <= limits.x && limits.x <= limits.y && limits.y <= domain.y && accuracy > 0. &&
          std::isfinite(accuracy)) ||
        std::ranges::any_of(curve.Controls(), [](const auto& h) { return !(h.w > 0.); })) {
        return {};
    }
    /*
     * SmCurve measures a degenerate interval by its chord. The same rule
     * applies if tessellation emitted no leaves.
     */
    const auto chord = [&]() -> std::optional<double> {
        const auto first = curve.Point(limits.x), last = curve.Point(limits.y);
        if (!first || !last) {
            return {};
        }
        return glm::distance(*first, *last);
    };
    if (limits.y - limits.x < kZero) {
        return chord();
    }

    /*
     * Only intervals are retained for length. The integrator needs the total
     * leaf count before sharing the error budget across the ordered leaves.
     */
    std::array<glm::dvec2, 32> local;
    std::size_t                used = 0;
    std::vector<glm::dvec2>    extra;
    const auto append = [&](glm::dvec2 interval, double, std::span<const glm::dvec4>) {
        if (used < local.size()) {
            local[used++] = interval;
        } else {
            extra.push_back(interval);
        }
    };
    try {
        if (!Detail::CurvePartition(90., append).Build(curve, limits, 10.)) {
            return {};
        }
    } catch (const std::bad_alloc&) {
        return {};
    }
    if (!used) {
        return chord();
    }
    const double eps    = accuracy / double(used + extra.size());
    double       length = 0.;
    const auto   sum    = [&](std::span<const glm::dvec2> spans) {
        for (const auto& interval : spans) {
            if (curve.Space().Degree() == 1) {
                const auto p = curve.Point(interval.x), q = curve.Point(interval.y);
                if (!p || !q) {
                    return false;
                }
                length += glm::distance(*p, *q);
            } else {
                auto value = Integrate(curve, interval, eps);
                if (!value) {
                    value = RetryLeaf(curve, interval, eps);
                    if (!value) {
                        return false;
                    }
                }
                length += *value;
            }
        }
        return std::isfinite(length);
    };
    try {
        if (!sum(std::span(local).first(used)) || !sum(extra)) {
            return {};
        }
    } catch (const std::bad_alloc&) {
        return {};
    }
    return length;
}
}
