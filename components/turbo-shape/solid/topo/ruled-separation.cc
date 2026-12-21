/**
 * @file ruled-separation.cc
 * @brief Certifies clearance between close curved extrusion walls in homogeneous coordinates.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "ruled-separation.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {
namespace {
using Point = glm::dvec3;
using Hull  = std::array<Point, 6>;
using Net   = std::span<const glm::dvec4, 6>;

/**
 * @brief Reads exactly one positive bi-degree (2,1) Bezier chart.
 * @param surface Verified tensor or another support type.
 * @return Eligible control net, otherwise null.
 */
const Tensor* QuadraticWall(const Surface& surface) noexcept {
    const auto* net = std::get_if<Tensor>(surface.Form());
    if (!net || net->basis_[0].Degree() != 2 || net->basis_[0].Count() != 3 ||
        net->basis_[1].Degree() != 1 || net->basis_[1].Count() != 2) {
        return nullptr;
    }
    return net;
}

/**
 * @brief Tries the plane spanned by a rim chord and a wall generator.
 * @param a First Cartesian control hull.
 * @param b Second Cartesian control hull.
 * @param margin Minimum separation.
 * @return True on strict separation of all twelve controls.
 */
bool Across(const Hull& a, const Hull& b, double margin) noexcept {
    const auto normal = glm::cross(a[2] - a[0], a[3] - a[0]);
    const auto length = glm::length(normal);
    if (!(length > 0. && std::isfinite(length))) {
        return false;
    }
    const auto axis = normal / length;
    double     lo = 0., hi = 0.;
    for (const auto p : a) {
        const auto d = glm::dot(p - a[0], axis);
        lo           = std::min(lo, d);
        hi           = std::max(hi, d);
    }
    const auto sign = glm::dot(b.front() - a[0], axis) > hi;
    for (const auto p : b) {
        const auto d = glm::dot(p - a[0], axis);
        if (!(sign ? d > hi + margin : d < lo - margin)) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Refines the more strongly curved hull until both children are disjoint.
 * @param a First homogeneous control net.
 * @param b Second homogeneous control net.
 * @param margin Minimum distance.
 * @param work Remaining control visits.
 * @param depth Maximum further bisections on this path.
 * @return False on unresolved contact or budget exhaustion.
 */
bool Disjoint(Net a, Net b, double margin, std::size_t& work, unsigned depth) noexcept {
    if (work < 36) {
        return false;
    }
    work -= 36;
    Hull x, y;
    for (unsigned i = 0; i < 6; ++i) {
        x[i] = Point(a[i]) / a[i].w;
        y[i] = Point(b[i]) / b[i].w;
    }
    if (Across(x, y, margin) || Across(y, x, margin)) {
        return true;
    }
    if (!depth) {
        return false;
    }
    const auto bend = [](const Hull& h) {
        return std::max(
            glm::length((h[0] - h[1]) + (h[2] - h[1])), glm::length((h[3] - h[4]) + (h[5] - h[4])));
    };
    if (bend(x) < bend(y)) {
        std::swap(a, b);
    }
    std::array<glm::dvec4, 6> left, right;
    for (unsigned j : {0u, 3u}) {
        left[j]      = a[j];
        left[j + 1]  = .5 * a[j] + .5 * a[j + 1];
        right[j + 1] = .5 * a[j + 1] + .5 * a[j + 2];
        right[j + 2] = a[j + 2];
        left[j + 2] = right[j] = .5 * left[j + 1] + .5 * right[j + 1];
    }
    return Disjoint(left, b, margin, work, depth - 1) &&
           Disjoint(right, b, margin, work, depth - 1);
}
}

/**
 * @brief Specializes the bounded refinement check to two regular ruled walls.
 * @param first First support.
 * @param second Second support.
 * @param margin Minimum gap after rounding and trim uncertainty.
 * @param work Remaining shared hull budget.
 * @return True on certified separation.
 */
bool SeparateRuled(const Surface& first, const Surface& second, double margin, std::size_t& work) {
    const auto* a = QuadraticWall(first);
    const auto* b = QuadraticWall(second);
    if (!a || !b) {
        return false;
    }
    return Disjoint(Net(a->controls_), Net(b->controls_), margin, work, 24);
}
}
