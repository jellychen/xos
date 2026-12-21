/**
 * @file arc-parameter.cc
 * @brief Resolves signed physical distances on native spline intervals.
 * @details C++20 adaptation of NVIDIA USD BRep v1.0.1 SMLib. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "measure.h"

#include <glm/geometric.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <new>

namespace XOS::TS::Solid {

namespace {

/**
 * @brief Unscaled SMLib numerical zero for knot merging and parameter motion.
 */
constexpr double kZero = 1.e-12;

/**
 * @brief Refines the signed residual with the step and overshoot rules of SmCurve.
 * @param curve Spatial spline.
 * @param span Initial knot interval clipped at the start.
 * @param distance Signed remaining distance.
 * @param forward Increasing native parameter direction.
 * @param length Measured length of the clipped span.
 * @param tolerance Physical stopping threshold.
 * @param parameterTolerance Native stagnation threshold.
 * @return Native parameter and overshoot flag, or no value if refinement fails.
 */
std::optional<std::pair<double, bool>> RefineDistance(
    const Curve& curve,
    glm::dvec2   span,
    double       distance,
    bool         forward,
    double       length,
    double       tolerance,
    double       parameterTolerance) noexcept {
    const auto    domain   = curve.Space().Range();
    const double  start    = forward ? span.x : span.y;
    double        t        = start + (span.y - span.x) * (distance / length);
    double        previous = 1.e20;
    unsigned long outside  = 0;

    /*
     * SmExtent1d keeps the previous limits when an iterate would reverse
     * the interval. The final measurement follows the hundredth update.
     */
    for (unsigned step = 0; step <= 100; ++step) {
        const glm::dvec2 interval = forward ? glm::dvec2(start, t) : glm::dvec2(t, start);
        if (interval.x <= interval.y) {
            span = interval;
        }
        const auto part = ArcLength(curve, span, tolerance);
        if (!part) {
            return {};
        }
        const double error = (forward ? *part : -*part) - distance;
        if (std::abs(error) < tolerance || step == 100) {
            return std::pair{t, false};
        }
        const auto jet = curve.Jet(t, 1);
        if (!jet) {
            return {};
        }
        double delta = -error / glm::length((*jet)[1]);
        if (std::abs(delta) < parameterTolerance ||
            (step > 30 && std::abs(delta - previous) < parameterTolerance)) {
            return {};
        }

        /*
         * Preserve the unsigned ULONG counter used by SmCurve. A decrement
         * at zero wraps and triggers the past-end exit on the lower side.
         */
        const double old = t;
        t += delta;
        if (t < domain.x && delta < 0.) {
            --outside;
        } else if (t > domain.y && delta > 0.) {
            ++outside;
        }
        t     = std::clamp(t, domain.x, domain.y);
        delta = t - old;
        if (outside >= 3) {
            return std::pair{t, true};
        }
        if (std::abs(delta) > std::abs(.9999 * previous) && delta * previous < 0.) {
            delta /= 2.;
            t = std::clamp(old + delta, domain.x, domain.y);
        }
        previous = delta;
    }
    return {};
}
}

/**
 * @brief Follows the signed knot walk and Newton iteration of SmCurve.
 * @param curve Spatial spline borrowed for this call.
 * @param start Native start parameter.
 * @param distance Signed displacement in model units.
 * @return End parameter and past-end flag, or no value on invalid input or stalled iteration.
 */
std::optional<std::pair<double, bool>>
FindParameterAtArcLength(const Curve& curve, double start, double distance) noexcept {
    const auto domain = curve.Space().Range();
    if (!(domain.x <= start && start <= domain.y && std::isfinite(distance))) {
        return {};
    }
    const double parameterTolerance = (domain.y - domain.x + 1.) * kZero;
    const double tolerance          = ((std::abs(distance) + 1.) * 1.e-6) * .01;
    const bool   forward            = distance >= 0.;

    /*
     * Retain the first knot in each numerical cluster as in sm_GetKnots.
     * Small knot vectors stay on the stack for the entire walk.
     */
    const auto             knots = curve.Space().Knots();
    std::array<double, 64> local;
    std::vector<double>    overflow;
    if (knots.size() > local.size()) {
        try {
            overflow.resize(knots.size());
        } catch (const std::bad_alloc&) {
            return {};
        }
    }
    auto        unique = overflow.empty() ? std::span<double>(local) : std::span<double>(overflow);
    std::size_t count  = 0;
    for (double u : knots) {
        if (u < domain.x || u > domain.y) {
            continue;
        }
        if (!count || std::abs(unique[count - 1] - u) > kZero) {
            unique[count++] = u;
        }
    }
    if (count < 2) {
        return {};
    }

    /*
     * Start on the upper span of an interior knot, including backward walks
     * whose initial interval can therefore have zero length.
     */
    const auto upper     = std::upper_bound(unique.begin(), unique.begin() + count, start);
    auto       i         = std::min(count - 2, std::size_t(upper - unique.begin() - 1));
    double     remaining = std::abs(distance);
    for (;;) {
        const glm::dvec2 span =
            forward ? glm::dvec2(start, unique[i + 1]) : glm::dvec2(unique[i], start);
        const auto length = ArcLength(curve, span, tolerance);
        if (!length) {
            return {};
        }
        if (*length > remaining) {
            return RefineDistance(
                curve,
                span,
                forward ? remaining : -remaining,
                forward,
                *length,
                tolerance,
                parameterTolerance);
        }
        remaining -= *length;
        start = forward ? span.y : span.x;
        if (remaining < tolerance) {
            return std::pair{start, false};
        }
        if (forward ? i + 2 == count : i == 0) {
            return std::pair{start, true};
        }
        if (forward) {
            ++i;
        } else {
            --i;
        }
    }
}
}
