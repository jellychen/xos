/**
 * @file rail-zone.cc
 * @brief Measures drop residuals and bounds the entire rational lift in Bernstein form.
 * @details Sampling follows SmSurfaceDropLib.cpp and SmEdgeuse.cpp. See solid/NOTICE.
 */

#include "rail-zone.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {
namespace {

using Span = std::array<glm::dvec3, 4>;

/**
 * @brief Bounds XY separation for a cubic with quarter-parameter values in Z.
 * @details Substitution gives a degree-six homogeneous lift. Multiplying the
 * denominator by the spatial cubic gives degree nine. The binomial divisor
 * cancels in the residual divided by the corresponding positive weight.
 * @param p Spatial XY and unwrapped longitude.
 * @param net Four rational quadrants in the base row.
 * @param quarter Index of the polynomial piece to extend across this interval.
 * @return Convex hull bound, infinite when weights cannot certify this interval.
 */
double Bound(const Span& p, const Tensor& net, unsigned quarter) {
    constexpr std::array      choose{1., 3., 3., 1.};
    const auto*               row = net.controls_.data() + 2 * quarter;
    std::array<glm::dvec3, 7> lift{};
    for (unsigned i = 0; i < 4; ++i) {
        const double a = p[i].z - quarter;
        for (unsigned j = 0; j < 4; ++j) {
            const double b = p[j].z - quarter;
            const auto   q =
                ((1. - a) * (1. - b)) * row[0] + (2. * a * (1. - b)) * row[1] + (a * b) * row[2];
            lift[i + j] += (choose[i] * choose[j]) * glm::dvec3(q.x, q.y, q.w);
        }
    }

    std::array<glm::dvec3, 10> residual{};
    for (unsigned i = 0; i < lift.size(); ++i) {
        for (unsigned j = 0; j < 4; ++j) {
            residual[i + j] += choose[j] * (lift[i] - lift[i].z * glm::dvec3(p[j].x, p[j].y, 0.));
        }
    }
    double peak = 0.;
    for (const auto& v : residual) {
        const double square = (v.x * v.x + v.y * v.y) / (v.z * v.z);
        if (!(v.z > 0. && std::isfinite(square))) {
            return std::numeric_limits<double>::infinity();
        }
        peak = std::max(peak, square);
    }
    return std::sqrt(peak);
}

/**
 * @brief Covers both sides of a knot by bounding each polynomial over the whole subspan.
 * @param p Cubic controls.
 * @param net Cylinder net.
 * @param limit Remaining contact budget.
 * @param depth Number of bisections.
 * @return Maximum certified separation, infinite on exhaustion.
 */
double Cover(const Span& p, const Tensor& net, double limit, unsigned depth) {
    const auto first = std::min(3u, unsigned(p.front().z));
    const auto last  = std::min(3u, unsigned(p.back().z));
    double     bound = Bound(p, net, first);
    for (auto q = first + 1; q <= last; ++q) {
        bound = std::max(bound, Bound(p, net, q));
    }
    if (bound <= limit || depth == 12) {
        return bound;
    }

    const auto   a = .5 * (p[0] + p[1]), b = .5 * (p[1] + p[2]), c = .5 * (p[2] + p[3]);
    const auto   d = .5 * (a + b), e = .5 * (b + c), m = .5 * (d + e);
    const double left = Cover({p[0], a, d, m}, net, limit, depth + 1);
    return left > limit ? left : std::max(left, Cover({m, e, c, p[3]}, net, limit, depth + 1));
}

}

/**
 * @brief Intersects an increasing cubic rail with the next radial half-line.
 * @param curve One simple counterclockwise turn.
 * @param direction Ray in the stock plane, less than half a turn from the last station.
 * @param span First control of the current cubic, advanced monotonically.
 * @return Native curve parameter at the ray.
 */
double RailZone::Station(const Curve& curve, const glm::dvec3& direction, std::size_t& span) {
    const auto p     = curve.Controls();
    const auto knots = curve.Space().Knots();
    if (curve.Space().Degree() != 3 || (p.size() - 1) % 3 || span % 3 || span > p.size() - 4) {
        return std::numeric_limits<double>::quiet_NaN();
    }
    const auto side = [&](std::size_t i) { return direction.x * p[i].y - direction.y * p[i].x; };
    while (span + 4 < p.size() && side(span + 3) < 0.) {
        span += 3;
    }
    const double a = side(span), b = side(span + 1), c = side(span + 2), d = side(span + 3);
    double       lo = 0., hi = 1.;
    for (unsigned i = 0; i < 48; ++i) {
        const double t = .5 * (lo + hi), s = 1. - t;
        if (s * s * (s * a + 3. * t * b) + t * t * (3. * s * c + t * d) < 0.) {
            lo = t;
        } else {
            hi = t;
        }
    }
    return std::lerp(knots[span + 3], knots[span + 4], .5 * (lo + hi));
}

/**
 * @brief Applies the drop-span probes, then independently certifies the complete curve.
 * @param wall Stock support with four equal knot intervals.
 * @param rail Spatial contact.
 * @param trim Increasing longitude and constant height.
 * @param roundoff Numerical budget, included in the final bound.
 * @return Zone and bound only if the lift fits inside that zone.
 */
std::optional<RailZone>
RailZone::Check(const Surface& wall, const Curve& rail, const Curve& trim, double roundoff) {
    const auto* net   = wall.ControlNet();
    const auto  uv    = trim.Controls();
    const auto  poles = rail.Controls();
    if (!net || net->basis_[0].Degree() != 2 || net->basis_[0].Count() != 9 ||
        net->basis_[1].Count() != 2 || rail.Space().Degree() != 3 || (uv.size() - 1) % 3 ||
        trim.Space().Degree() != 3 || trim.Space().Range() != rail.Space().Range() ||
        poles.size() != uv.size() || !(roundoff > 0.)) {
        return {};
    }
    const double quarter = net->basis_[0].Range().y / 4.;
    const double radius  = net->controls_[0].x;
    if (!(quarter > 0. && radius > 0.) || uv.front().x != 0. || uv.back().x != 4. * quarter) {
        return {};
    }
    double     normal = 0., tangent = 0.;
    const auto measure = [&](const glm::dvec3& p, const glm::dvec3& q) {
        const auto v = p - q;
        normal       = std::max(normal, std::abs((v.x * q.x + v.y * q.y) / radius));
        tangent      = std::max(tangent, std::abs((v.x * q.y - v.y * q.x) / radius));
    };
    const auto knots      = rail.Space().Knots();
    const auto parameters = trim.Space().Knots();
    for (std::size_t i = 0; i < knots.size(); ++i) {
        if (std::abs(parameters[i] - knots[i]) > roundoff ||
            (i >= 4 && i < uv.size() && ((i % 3 == 1) != (knots[i] > knots[i - 1])))) {
            return {};
        }
    }
    for (std::size_t i = 0; i < uv.size(); ++i) {
        if (uv[i].w != 1. || poles[i].w != 1. || uv[i].y != poles[i].z || uv[i].y != uv.front().y ||
            (i && !(uv[i].x > uv[i - 1].x))) {
            return {};
        }
        if (!i || i % 3) {
            continue;
        }
        for (double f : {.25, .5, .75}) {
            const double t = std::lerp(knots[i], knots[i + 1], f);
            const auto   p = rail.Point(t);
            const auto   a = trim.Point(t);
            if (!p || !a) {
                return {};
            }
            const auto q = wall.Point(a->x, a->y);
            if (!q) {
                return {};
            }
            measure(*p, *q);
        }
    }

    // SmCrvOnSurf checks twenty normal lines after the per-span probes.
    // For this single-turn rail the nearest solution lies on the positive ray.
    std::size_t span  = 0;
    const auto  range = trim.Space().Range();
    for (unsigned i = 0; i < 20; ++i) {
        const auto a = trim.Point(std::lerp(range.x, range.y, double(i) / 19.));
        if (!a) {
            return {};
        }
        const auto q = wall.Point(a->x, a->y);
        if (!q) {
            return {};
        }
        const auto p = rail.Point(i == 0 ? range.x : i == 19 ? range.y : Station(rail, *q, span));
        if (!p || !(p->x * q->x + p->y * q->y > 0.)) {
            return {};
        }
        measure(*p, *q);
    }
    const double zone = std::max(4.e-5, 2. * std::sqrt(normal * normal + tangent * tangent));
    if (!(zone > roundoff && std::isfinite(zone))) {
        return {};
    }
    double peak = 0.;
    for (std::size_t i = 0; i + 3 < uv.size(); i += 3) {
        Span p;
        for (unsigned j = 0; j < 4; ++j) {
            p[j] = {poles[i + j].x, poles[i + j].y, uv[i + j].x / quarter};
        }
        peak = std::max(peak, Cover(p, *net, zone - roundoff, 0));
        if (!(peak + roundoff <= zone)) {
            return {};
        }
    }
    return RailZone{zone, peak + roundoff};
}

}
