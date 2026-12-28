/**
 * @file span-gap.cc
 * @brief Compares polynomial and rational boundary lifts over every common parameter interval.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "span-gap.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <type_traits>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace Detail {
namespace {
using Point = glm::dvec3;
template <typename Control>
using Net                 = std::array<Control, 17>;
constexpr double kFailure = std::numeric_limits<double>::infinity();

/**
 * @brief Restricts a Bezier span by evaluating its blossom in either direction.
 * @param curve One polynomial or rational span.
 * @param from Initial native parameter.
 * @param to Final native parameter.
 * @param degree Common degree after elevation.
 * @param result Shared-degree control points of the restricted span.
 * @return False when the interval extends past the source span.
 */
template <typename Control>
bool Restrict(
    const Curve&  curve,
    double        from,
    double        to,
    unsigned      degree,
    Net<Control>& result) noexcept {
    const auto range    = curve.Space().Range();
    const auto p        = curve.Space().Degree();
    const auto controls = curve.Controls();
    if (p > degree || degree > 16 || controls.size() != p + 1 || !(range.y > range.x)) {
        return false;
    }
    const double a = (from - range.x) / (range.y - range.x);
    const double b = (to - range.x) / (range.y - range.x);
    if (!(a >= 0. && b >= 0. && a <= 1. && b <= 1.)) {
        return false;
    }

    /*
     * Reuse the left and right de Casteljau triangles. First take [0,high],
     * then take [low,high] in that curve's own parameterization.
     */
    Net<Control> work;
    for (unsigned i = 0; i <= p; ++i) {
        work[i] = Control(controls[i]);
    }
    const double high = std::max(a, b), low = std::min(a, b);
    result[0] = work[0];
    for (unsigned level = 1; level <= p; ++level) {
        for (unsigned i = 0; i <= p - level; ++i) {
            work[i] = (1. - high) * work[i] + high * work[i + 1];
        }
        result[level] = work[0];
    }
    if (low > 0.) {
        const double t = low / high;
        for (unsigned level = 1; level <= p; ++level) {
            for (unsigned i = 0; i <= p - level; ++i) {
                result[i] = (1. - t) * result[i] + t * result[i + 1];
            }
        }
    }
    if (b < a) {
        std::reverse(result.begin(), result.begin() + p + 1);
    }
    for (unsigned q = p + 1; q <= degree; ++q) {
        result[q] = result[q - 1];
        for (unsigned i = q - 1; i > 0; --i) {
            const double t = double(i) / q;
            result[i]      = (1. - t) * result[i] + t * result[i - 1];
        }
    }
    return true;
}

/**
 * @brief Bounds two polynomial spans at their common degree.
 * @param a First restricted net.
 * @param b Second restricted net.
 * @param degree Common degree.
 * @return Largest control separation or infinity for unrepresentable data.
 */
double Distance(const Net<Point>& a, const Net<Point>& b, unsigned degree) noexcept {
    double largest = 0.;
    for (unsigned i = 0; i <= degree; ++i) {
        const auto delta = glm::length(a[i] - b[i]);
        if (!std::isfinite(delta)) {
            return kFailure;
        }
        largest = std::max(largest, delta);
    }
    return largest;
}

/**
 * @brief Bounds the complete rational difference with positive Bernstein weights.
 * @param a Restricted homogeneous edge net.
 * @param b Restricted homogeneous boundary net.
 * @param degree Common degree after elevation.
 * @return Upper bound on spatial distance, or infinity if either denominator is unsafe.
 */
double Distance(const Net<glm::dvec4>& a, const Net<glm::dvec4>& b, unsigned degree) noexcept {
    /*
     * Write A / w - B / v as (A v - B w) / (w v). In each product coefficient
     * the common binomial divisor cancels. The rational difference is a convex
     * combination of the resulting vectors, even for unequal knot partitions.
     */
    std::array<double, 17> choose;
    choose[0] = 1.;
    for (unsigned i = 1; i <= degree; ++i) {
        choose[i] = choose[i - 1] * (degree - i + 1) / i;
    }
    double largest = 0.;
    for (unsigned k = 0; k <= 2 * degree; ++k) {
        Point  numerator{};
        double weight = 0.;
        for (unsigned i = k > degree ? k - degree : 0; i <= std::min(k, degree); ++i) {
            const auto j      = k - i;
            const auto factor = choose[i] * choose[j];
            numerator += factor * (Point(a[i]) * b[j].w - Point(b[j]) * a[i].w);
            weight += factor * a[i].w * b[j].w;
        }
        if (!(weight > 0. && std::isfinite(weight))) {
            return kFailure;
        }
        const auto d = glm::length(numerator / weight);
        if (!std::isfinite(d)) {
            return kFailure;
        }
        largest = std::max(largest, d);
    }
    return largest;
}

/**
 * @brief Bounds coordinate magnitudes and derivative speeds on each positive-weight span.
 * @param pieces Increasing spans of one curve.
 * @param magnitude Largest absolute coordinate over both source nets.
 * @param conditioning Largest weight ratio of either source.
 * @param rational Include the derivative of the positive denominator.
 * @return Upper speed bound, in distance per native parameter.
 */
double Speed(
    std::span<const Curve> pieces,
    double&                magnitude,
    double&                conditioning,
    bool                   rational) noexcept {
    double speed = 0.;
    for (const auto& piece : pieces) {
        const auto pts      = piece.Controls();
        const auto interval = piece.Space().Range();
        if (rational) {
            /*
             * For homogeneous controls (w P, w), each derivative term of
             * N' - C W' equals w1 (P1 - P0) + (w1 - w0) (P0 - C),
             * scaled by degree / interval. C lies in the local control box.
             * Using absolute positions here makes a tiny end span acquire
             * an arbitrarily high speed when translated away from the origin.
             */
            double lo = kFailure, hi = 0., radius = 0., step = 0., variation = 0.;
            Point  low(kFailure), high(-kFailure), previous{};
            for (std::size_t i = 0; i < pts.size(); ++i) {
                const auto& p = pts[i];
                if (!(p.w > 1e-100 && p.w < 1e100)) {
                    return kFailure;
                }
                const auto position = Point(p) / p.w;
                const auto distance = glm::length(position);
                if (!std::isfinite(distance)) {
                    return kFailure;
                }
                lo     = std::min(lo, p.w);
                hi     = std::max(hi, p.w);
                radius = std::max(radius, distance);
                low    = glm::min(low, position);
                high   = glm::max(high, position);
                if (i) {
                    step      = std::max(step, glm::length(position - previous));
                    variation = std::max(variation, std::abs(p.w - pts[i - 1].w));
                }
                previous = position;
            }
            const auto pad = Gamma(8) * radius;
            const auto bound =
                (hi / lo) * (step + pad) + (variation / lo) * (glm::length(high - low) + pad);
            magnitude    = std::max(magnitude, radius);
            conditioning = std::max(conditioning, hi / lo);
            speed        = std::max(
                speed,
                (1. + Gamma(16)) * piece.Space().Degree() * bound / (interval.y - interval.x));
            continue;
        }
        for (std::size_t i = 0; i < pts.size(); ++i) {
            const auto& p = pts[i];
            magnitude     = std::max({magnitude, std::abs(p.x), std::abs(p.y), std::abs(p.z)});
            if (i) {
                speed = std::max(
                    speed,
                    piece.Space().Degree() * glm::length(Point(p - pts[i - 1])) /
                        (interval.y - interval.x));
            }
        }
    }
    return speed;
}

/**
 * @brief Walks the union of both knot partitions and every change of map slope.
 * @param edge Spatial edge spans ordered by knot.
 * @param iso Native patch boundary spans ordered by knot.
 * @param nodes Increasing edge parameters paired with monotone boundary parameters.
 * @return Norm bound including partition and extraction roundoff, or infinity.
 */
template <typename Control>
double CompareSpans(
    std::span<const Curve>      edge,
    std::span<const Curve>      iso,
    std::span<const glm::dvec2> nodes) noexcept {
    if (edge.empty() || iso.empty() || nodes.size() < 2) {
        return kFailure;
    }
    const auto     p    = std::max(edge.front().Space().Degree(), iso.front().Space().Degree());
    double         size = 0.;
    constexpr bool kRational    = std::is_same_v<Control, glm::dvec4>;
    double         conditioning = 1.;
    const auto     edgeSpeed    = Speed(edge, size, conditioning, kRational);
    const auto     isoSpeed     = Speed(iso, size, conditioning, kRational);
    if (!std::isfinite(edgeSpeed) || !std::isfinite(isoSpeed)) {
        return kFailure;
    }
    double       largest = 0., shift = 0.;
    std::size_t  at = 0;
    Net<Control> a, b;
    for (std::size_t i = 1; i < nodes.size(); ++i) {
        const auto   start = nodes[i - 1], end = nodes[i];
        const double width = end.x - start.x;
        if (!(width > 0.) || !std::isfinite(width)) {
            return kFailure;
        }
        const auto first = std::min(start.y, end.y);
        const auto last  = std::max(start.y, end.y);
        const auto boundary =
            std::lower_bound(iso.begin(), iso.end(), last, [](const Curve& c, double s) {
                return c.Space().Range().y < s;
            });
        if (boundary == iso.end() || boundary->Space().Range().x > first) {
            return kFailure;
        }
        double t = start.x, s = start.y;
        while (t < end.x) {
            while (at < edge.size() && edge[at].Space().Range().y <= t) {
                ++at;
            }
            if (at == edge.size()) {
                return kFailure;
            }
            const double next = std::min(end.x, edge[at].Space().Range().y);
            const double mapped =
                next == end.x
                    ? end.y
                    : std::clamp(
                          start.y + (end.y - start.y) * ((next - start.x) / width), first, last);
            if (!(next > t) || !Restrict(edge[at], t, next, p, a) ||
                !Restrict(*boundary, s, mapped, p, b)) {
                return kFailure;
            }
            largest = std::max(largest, Distance(a, b, p));
            t       = next;
            s       = mapped;
        }
        shift = std::max(
            shift,
            edgeSpeed * std::max(std::abs(start.x), std::abs(end.x)) +
                isoSpeed * std::max(std::abs(start.y), std::abs(end.y)));
    }

    /*
     * Each refinement remains a convex combination. Include the accumulated
     * extraction, degree elevation, map evaluation and translated-knot errors.
     */
    const auto   work = (edge.size() + iso.size() + nodes.size()) * p;
    const double allowance =
        (8. * Gamma(12 * (work + 1)) + 4. * Gamma(8 * p * p + 8)) * size + Gamma(16) * shift;
    return (largest + allowance * conditioning * conditioning) * (1. + Gamma(8));
}
}

/**
 * @brief Selects an ordinary or homogeneous control net for each shared interval.
 * @param edge Clamped edge pieces.
 * @param iso Clamped support pieces.
 * @param nodes Monotone parameter correspondence.
 * @param rational True when a non-unit weight requires a homogeneous comparison.
 * @return Whole-interval gap including arithmetic error or infinity.
 */
double SpanGap(
    std::span<const Curve>      edge,
    std::span<const Curve>      iso,
    std::span<const glm::dvec2> nodes,
    bool                        rational) noexcept {
    return rational ? CompareSpans<glm::dvec4>(edge, iso, nodes)
                    : CompareSpans<Point>(edge, iso, nodes);
}
}

}
