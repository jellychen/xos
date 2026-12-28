/**
 * @file bridge.cc
 * @brief Connects planar edge chains using two independent boundary contact orders.
 * @details Adapted from SolidCraft bridge::blend_between, shape, third_derivative and
 * section. The result is an unstitched tensor. See solid/NOTICE.
 */

#include "bridge-grid.h"
#include "bridge-rail.h"
#include "held-kernel.h"

#include "solid/nurbs/homogeneous.h"
#include "solid/runtime/work-scope.h"

#include <algorithm>
#include <cmath>
#include <glm/geometric.hpp>

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

namespace XOS::TS::Solid {
namespace {

using Point = glm::dvec3;
using Rail  = Detail::BridgeRail;
using Pair  = std::array<Point, 2>;

/**
 * @brief Converts curvature change per arc length to a transverse third derivative.
 * @param first First derivative of the transverse section.
 * @param second Second derivative of the transverse section.
 * @param target Rate of change of the support curvature.
 * @return Normal component of the third derivative or no value on a singular contact.
 */
std::optional<Point> Third(Point first, Point second, Point target) {
    const double speed = glm::length(first);
    if (!(speed > 1e-12) || !std::isfinite(speed)) {
        return {};
    }
    const double square  = speed * speed;
    const auto   tangent = first * (1. / speed);
    const double dot     = glm::dot(first, second);
    const auto   rate    = second * (1. / speed) - first * (dot / (square * speed));
    const auto   normal  = second - tangent * glm::dot(second, tangent);
    const auto   rest    = rate * (-glm::dot(second, tangent)) - tangent * glm::dot(second, rate);
    const auto   value =
        (target * (square * square * speed) - rest * square + normal * (2. * dot)) * (1. / square);
    return value - tangent * glm::dot(value, tangent);
}

/**
 * @brief Writes one Hermite end of a station's transverse Bézier.
 * @details On an unbounded plane the five-point stencil evaluates a straight parameter
 * line. Keep the upstream stencil and its rounding, including for zero curvature.
 * @param controls Entire section, with disjoint leading and trailing contact rows.
 * @param end True for backward indices on the second side.
 * @param order Requested geometric contact.
 * @param point Boundary station.
 * @param leave Unit departure in the chosen support.
 * @param speed Parametric departure speed.
 * @param length Chain length used to scale the differentiation step.
 * @return False if the requested derivatives cannot be computed.
 */
bool Contact(
    std::span<Point> controls,
    bool             end,
    Continuity       order,
    Point            point,
    Point            leave,
    double           speed,
    double           length) {
    const auto at = [&](unsigned i) -> Point& {
        return controls[end ? controls.size() - 1 - i : i];
    };
    at(0) = point;
    if (order == Continuity::G0) {
        return true;
    }
    const double n = double(controls.size() - 1);
    at(1)          = point + leave * (speed / n);
    if (order == Continuity::G1) {
        return true;
    }

    const auto h = std::clamp(length * 1e-3, 1e-6, .5);
    const auto a = point - (2. * h) * leave, b = point - h * leave, c = point + h * leave,
               d      = point + (2. * h) * leave;
    const auto first  = (a - 8. * b + 8. * c - d) * (1. / (12. * h));
    const auto second = (-a + 16. * b - 30. * point + 16. * c - d) * (1. / (12. * h * h));
    const auto sigma  = glm::length(first);
    if (!(sigma > 1e-12) || !std::isfinite(sigma)) {
        return false;
    }
    const auto t      = first * (1. / sigma);
    const auto normal = second - t * glm::dot(second, t);
    const auto bend   = normal * (1. / (sigma * sigma));
    at(2)             = bend * (speed * speed / (n * (n - 1.))) + 2. * at(1) - point;
    if (order == Continuity::G2) {
        return true;
    }

    const auto   third = (-a + 2. * b - 2. * c + d) * (1. / (2. * h * h * h));
    const double dot   = glm::dot(first, second);
    const auto   rate  = second * (1. / sigma) - first * (dot / (sigma * sigma * sigma));
    const auto   variation =
        third - t * glm::dot(third, t) - rate * glm::dot(second, t) - t * glm::dot(second, rate);
    const auto change = (variation * (sigma * sigma) - normal * (2. * dot)) *
                        (1. / (sigma * sigma * sigma * sigma * sigma));
    const auto d3 = Third(
        (at(1) - point) * n,
        (point - at(1) * 2. + at(2)) * (n * (n - 1.)),
        glm::dot(t, leave) < 0. ? -change : change);
    if (!d3) {
        return false;
    }
    at(3) = *d3 * (1. / (n * (n - 1.) * (n - 2.))) + 3. * at(2) - 3. * at(1) + point;
    return true;
}

/**
 * @brief Samples the distance from the solved tensor to both input chains.
 * @param surface Open bridge over the unit square.
 * @param rails Ordered source segments.
 * @return Maximum over both 257-point grids or no result on evaluation failure.
 */
std::optional<double> Gap(const Surface& surface, const std::array<std::vector<Rail>, 2>& rails) {
    double worst = 0.;
    for (int side = 0; side < 2; ++side) {
        for (unsigned i = 0; i <= 256; ++i) {
            const auto p = surface.Point(i / 256., double(side));
            if (!p) {
                return {};
            }
            worst = std::max(worst, Rail::Nearest(rails[side], *p).y);
        }
    }
    if (!std::isfinite(worst)) {
        return {};
    }
    return worst;
}

}

/**
 * @brief Solves the open two-chain bridge without mutating either retained solid.
 * @param a First retained solid.
 * @param picksA Edge picks on the first solid.
 * @param b Second retained solid.
 * @param picksB Edge picks on the second solid.
 * @param orders Contact orders G0 through G3.
 * @param crown Relative end speed changes.
 * @param align Optional world-space departure targets.
 * @param seam Optional points selecting the two starting ends.
 * @param samples Number of uniform stations on each boundary.
 * @param method Preferred transverse construction for matching planar contacts.
 * @return Open sheet and sampled gap, absent on unsupported or uncertified geometry.
 */
std::optional<BridgeSheet> HeldKernel::BlendBetween(
    const HeldBody&           a,
    std::span<const Point>    picksA,
    const HeldBody&           b,
    std::span<const Point>    picksB,
    std::array<Continuity, 2> orders,
    glm::dvec2                crown,
    std::optional<Pair>       align,
    std::optional<Pair>       seam,
    unsigned                  samples,
    BridgeMethod              method) {
    if (samples < 5 || samples > 401 || WorkScope::Cancelled()) {
        return {};
    }
    for (int i = 0; i < 2; ++i) {
        if (orders[i] > Continuity::G3 || !(crown[i] >= -.9 && crown[i] <= 3.) ||
            (align && !Detail::Finite((*align)[i])) || (seam && !Detail::Finite((*seam)[i]))) {
            return {};
        }
    }
    std::array rails{Rail::Pick(a.Native(), picksA), Rail::Pick(b.Native(), picksB)};
    if (rails[0].empty() || rails[1].empty()) {
        return {};
    }
    Pair                middle;
    glm::dvec2          lengths;
    std::array<bool, 2> reverse{};
    for (int i = 0; i < 2; ++i) {
        const auto& last = rails[i].back();
        lengths[i]       = last.offset_ + last.length_;
        middle[i]        = Rail::At(rails[i], lengths[i] * .5).first;
        if (seam) {
            reverse[i] = Rail::Nearest(rails[i], (*seam)[i]).x > lengths[i] * .5;
        }
    }
    for (int i = 0; i < 2; ++i) {
        const auto direction = glm::normalize((align ? (*align)[i] : middle[1 - i]) - middle[i]);
        if (!Detail::Finite(direction)) {
            return {};
        }
        for (auto& edge : rails[i]) {
            if (!edge.Orient(direction, bool(align))) {
                return {};
            }
        }
    }
    const bool boundary = method == BridgeMethod::AUTOMATIC && rails[0].size() == 1 &&
                          rails[1].size() == 1 && !align && crown == glm::dvec2{} &&
                          orders[0] == orders[1] && orders[0] != Continuity::G0;
    const auto station = [&](int side, unsigned i, bool backwards) {
        if (boundary) {
            const auto& edge = rails[side].front();
            const auto  t    = double(i) / double(samples - 1);
            const auto  p =
                backwards ? (1. - t) * edge.b_ + t * edge.a_ : (1. - t) * edge.a_ + t * edge.b_;
            return std::pair{p, &edge};
        }
        const auto s = lengths[side] * double(i) / double(samples - 1);
        return Rail::At(rails[side], backwards ? lengths[side] - s : s);
    };
    if (!seam) {
        glm::dvec2 cost{0.};
        for (unsigned i = 0; i < samples; ++i) {
            const auto p = station(0, i, false).first;
            cost.x += glm::distance(p, station(1, i, false).first);
            cost.y += glm::distance(p, station(1, i, true).first);
        }
        reverse[1] = cost.y < cost.x;
    }
    /*
     * A single pair of plane-supported straight rails can use the native boundary
     * derivative construction. Independent orders, alignment targets and relative
     * crown values carry the station solver's additional constraints.
     */
    const unsigned     degree = unsigned(orders[0]) + unsigned(orders[1]) + 1;
    const auto         stride = degree + 1;
    std::vector<Point> grid(samples * stride);
    for (unsigned i = 0; i < samples; ++i) {
        const std::array pair{station(0, i, reverse[0]), station(1, i, reverse[1])};
        const auto       chord = glm::distance(pair[0].first, pair[1].first);
        if (!(chord > 1e-9) || WorkScope::Cancelled()) {
            return {};
        }
        auto section = std::span(grid).subspan(i * stride, stride);
        for (int side = 0; side < 2; ++side) {
            const auto [p, edge] = pair[side];
            if (boundary) {
                const auto delta   = pair[1].first - pair[0].first;
                const auto tangent = edge->Tangent(delta, chord);
                if (!tangent || (side == 0 ? 1. : -1.) * glm::dot(edge->leave_, *tangent) <= 0.) {
                    return {};
                }
                section[side == 0 ? 0 : degree]     = p;
                section[side == 0 ? 1 : degree - 1] = *tangent;
                continue;
            }
            if (!Contact(
                    section,
                    side != 0,
                    orders[side],
                    p,
                    edge->leave_,
                    chord / 3. * (1. + crown[side]),
                    lengths[side])) {
                return {};
            }
        }
    }
    auto surface = Detail::BridgeGrid(grid, degree, boundary);
    if (!surface) {
        return {};
    }
    const auto gap = Gap(surface, rails);
    if (!gap || WorkScope::Cancelled()) {
        return {};
    }
    return BridgeSheet{std::move(surface), *gap};
}

}
