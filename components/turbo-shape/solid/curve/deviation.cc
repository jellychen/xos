/**
 * @file deviation.cc
 * @brief Bounds corresponding points of two clamped polynomial splines.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "deviation.h"

#include "span-gap.h"

#include "solid/nurbs/bezier-span.h"
#include "solid/nurbs/homogeneous.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace {

using Point   = glm::dvec3;
using Polygon = std::array<Point, 17>;

/**
 * @brief Reads a unit-weight spatial pole.
 * @param p Homogeneous spatial point.
 * @return Spatial numerator.
 */
Point Position(glm::dvec4 p) noexcept {
    return Point(p);
}

/**
 * @brief Embeds a unit-weight planar pole in the XY plane.
 * @param p Homogeneous planar point.
 * @return Spatial numerator.
 */
Point Position(glm::dvec3 p) noexcept {
    return {p.x, p.y, 0.};
}

/**
 * @brief Checks the complete support and measures coordinate scale in a shared local frame.
 * @param curve Input spline.
 * @param origin First spatial control of the first input.
 * @param scale Running maximum component magnitude.
 * @return True for a continuous clamped polynomial with finite local coordinates.
 */
bool Measure(const auto& curve, Point origin, double& scale) noexcept {
    const auto& space = curve.Space();
    const auto  k     = space.Knots();
    if (k.front() != space.Range().x || k.back() != space.Range().y) {
        return false;
    }
    for (std::size_t i = space.Degree() + 1; i < space.Count(); ++i) {
        if (k[i] == k[i - space.Degree()]) {
            return false;
        }
    }
    for (auto p : curve.Controls()) {
        const auto delta = Position(p) - origin;
        if (p[p.length() - 1] != 1. || !Detail::Finite(delta)) {
            return false;
        }
        scale = std::max({scale, std::abs(delta.x), std::abs(delta.y), std::abs(delta.z)});
    }
    return true;
}

/**
 * @brief Restricts a local polygon to the common interval and elevates its Bernstein degree.
 * @param curve Clamped source.
 * @param index Active knot span.
 * @param interval Common interval.
 * @param origin Shared translation.
 * @param degree Common degree.
 * @param net Receives the restricted controls.
 * @return True when the restriction is defined.
 */
bool Restrict(
    const auto& curve,
    std::size_t index,
    glm::dvec2  interval,
    Point       origin,
    unsigned    degree,
    Polygon&    net) noexcept {
    const auto d = curve.Space().Degree();
    for (unsigned j = 0; j <= d; ++j) {
        net[j] = Position(curve.Controls()[index - d + j]) - origin;
    }
    if (!Detail::BezierSpan(curve.Space(), index, interval.x, interval.y, net)) {
        return false;
    }
    for (unsigned q = d + 1; q <= degree; ++q) {
        net[q] = net[q - 1];
        for (unsigned j = q - 1; j > 0; --j) {
            const auto alpha = double(j) / q;
            net[j]           = (1. - alpha) * net[j] + alpha * net[j - 1];
        }
    }
    return true;
}

/**
 * @brief Bounds roundoff of the translation, knot refinement and repeated degree elevation.
 * @param space Original knot direction.
 * @param degree Common degree.
 * @param count Number of nonempty common intervals.
 * @param scale Largest local component.
 * @return Absolute allowance for a control coordinate.
 */
double Allowance(const Basis& space, unsigned degree, std::size_t count, double scale) noexcept {
    const auto d        = space.Degree();
    const auto inserted = (count - 1) * d + 2 * (d + 1) - space.Knots().size();
    /*
     * Each local restriction uses at most two triangular recurrences.
     */
    const auto levels = inserted ? std::max<std::size_t>(2 * d, inserted) : 0;
    auto       error  = Detail::Gamma(12 * (levels + 1)) * 2. * scale;
    if (degree > d) {
        error += Detail::Gamma(8 * degree) * (scale + error);
    }
    return error + Detail::Gamma(2) * scale;
}

/**
 * @brief Walks the merged knot vector once without allocating a refined copy of either spline.
 * @param a First polynomial spline.
 * @param b Second polynomial spline.
 * @param worst Receives the interval with the largest control gap if requested.
 * @return Complete distance bound or no value on incompatible domains or overflow.
 */
std::optional<double> Bound(const auto& a, const auto& b, glm::dvec2* worst) noexcept {
    const auto& sa = a.Space();
    const auto& sb = b.Space();
    const auto  ka = sa.Knots(), kb = sb.Knots();
    const auto  degree = std::max(sa.Degree(), sb.Degree());
    const auto  origin = Position(a.Controls().front());
    double      scale  = 0.;
    if (sa.Range() != sb.Range() || !Measure(a, origin, scale) || !Measure(b, origin, scale)) {
        return {};
    }
    std::size_t i = sa.Degree(), j = sb.Degree(), count = 0;
    double      left = ka[i], gap = 0.;
    const bool  squared = scale >= 0x1p-440 && scale <= 0x1p500;
    while (i < sa.Count() && j < sb.Count()) {
        const double     right = std::min(ka[i + 1], kb[j + 1]);
        const glm::dvec2 interval(left, right);
        Polygon          x, y;
        if (!Restrict(a, i, interval, origin, degree, x) ||
            !Restrict(b, j, interval, origin, degree, y)) {
            return {};
        }
        ++count;
        for (unsigned k = 0; k <= degree; ++k) {
            const auto delta = x[k] - y[k];
            const auto length =
                squared ? glm::dot(delta, delta) : std::hypot(delta.x, delta.y, delta.z);
            if (!std::isfinite(length)) {
                return {};
            }
            /*
             * A shared endpoint belongs to the first span in a tie.
             */
            if (worst && ((k && length > gap) || (count == 1 && !k))) {
                *worst = interval;
            }
            gap = std::max(gap, length);
        }
        while (i < sa.Count() && ka[i + 1] == right) {
            ++i;
        }
        while (j < sb.Count() && kb[j + 1] == right) {
            ++j;
        }
        left = right;
    }
    if (!count || left != sa.Range().y) {
        return {};
    }
    if (squared) {
        gap = std::sqrt(gap);
    }
    const auto rounding = Allowance(sa, degree, count, scale) + Allowance(sb, degree, count, scale);
    const double value  = (gap * (1. + Detail::Gamma(8)) + 4. * rounding) * (1. + Detail::Gamma(2));
    const auto   result = scale > 0. ? std::nextafter(
                                         value + 4096. * std::numeric_limits<double>::denorm_min(),
                                         std::numeric_limits<double>::infinity())
                                     : 0.;
    if (!std::isfinite(result)) {
        return {};
    }
    return result;
}

}

/**
 * @brief Bounds spatial separation at every shared native parameter using control hulls.
 * @param a First clamped unit-weight curve.
 * @param b Second clamped unit-weight curve on the same domain.
 * @param worst Optional output interval with the largest control gap.
 * @return An upper bound, or no value for incompatible, rational or unsupported input.
 */
std::optional<double> CurveDistance(const Curve& a, const Curve& b, glm::dvec2* worst) noexcept {
    return Bound(a, b, worst);
}

/**
 * @brief Bounds planar separation over the common parameter domain.
 * @param a First clamped unit-weight spline.
 * @param b Second clamped unit-weight spline.
 * @return An upper bound or no value on incompatible input or overflow.
 */
std::optional<double> SplineDistanceBound(const UVSpline& a, const UVSpline& b) noexcept {
    return Bound(a, b, nullptr);
}

}
