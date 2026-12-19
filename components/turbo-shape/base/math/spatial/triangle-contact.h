/**
 * @file triangle-contact.h
 * @brief Tests geometric intersections while allowing shared boundary features.
 */

#ifndef TS_BASE_MATH_SPATIAL_TRIANGLE_CONTACT_H
#define TS_BASE_MATH_SPATIAL_TRIANGLE_CONTACT_H

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <limits>

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>

namespace XOS::TS::Detail::TriangleContact {

using Positions = std::array<glm::dvec3, 3>;

/**
 * @brief Tests a separating axis on two triangles or one triangle and a collapsed segment.
 * @param a First set of corners relative to the common origin.
 * @param b Second set of corners in the same frame.
 * @param axis Candidate axis, which can vanish for parallel edges.
 * @param extent Per-coordinate upper bound on point magnitudes.
 * @return True only for a gap larger than the projection rounding allowance.
 */
[[nodiscard]] inline bool Separated(
    const Positions&  a,
    const Positions&  b,
    const glm::dvec3& axis,
    const glm::dvec3& extent) {
    constexpr double kTolerance = 32 * std::numeric_limits<double>::epsilon();
    const double     error      = kTolerance * glm::dot(glm::abs(axis), extent);
    const double     p = glm::dot(a[0], axis), q = glm::dot(a[1], axis), r = glm::dot(a[2], axis);
    const double     x = glm::dot(b[0], axis), y = glm::dot(b[1], axis), z = glm::dot(b[2], axis);
    return std::max({p, q, r}) + error < std::min({x, y, z}) ||
           std::max({x, y, z}) + error < std::min({p, q, r});
}

/**
 * @brief Applies the separating axis test including in-plane axes for coplanar input.
 * @param a First triangle or segment represented by two equal corners.
 * @param b Second triangle or segment, with at least one full triangle in the pair.
 * @param extent Bounds on absolute coordinate values in the common frame.
 * @return True for a crossing, overlap or touch.
 */
[[nodiscard]] inline bool
Overlaps(const Positions& a, const Positions& b, const glm::dvec3& extent) {
    const Positions u{a[1] - a[0], a[2] - a[1], a[0] - a[2]};
    const Positions v{b[1] - b[0], b[2] - b[1], b[0] - b[2]};
    const auto      n = glm::cross(u[0], u[1]), m = glm::cross(v[0], v[1]);
    if (Separated(a, b, n, extent) || Separated(a, b, m, extent)) {
        return false;
    }
    for (size_t i = 0; i < 3; ++i) {
        /*
         * The cross products of coplanar edges are all normal to their plane.
         * Include perpendiculars within the plane to separate disjoint intervals.
         */
        if (Separated(a, b, glm::cross(n, u[i]), extent) ||
            Separated(a, b, glm::cross(m, v[i]), extent)) {
            return false;
        }
        for (const auto& edge : v) {
            if (Separated(a, b, glm::cross(u[i], edge), extent)) {
                return false;
            }
        }
    }
    return !Separated(a, b, glm::cross(m, u[0]), extent) &&
           !Separated(a, b, glm::cross(n, v[0]), extent);
}

/**
 * @brief Distinguishes intended shared features from penetration and coincident geometry.
 * @param first Triangle from the candidate surface.
 * @param second Distinct triangle whose bounds overlap the first.
 * @param position Callable returning a double-precision position for a vertex.
 * @return True when the pair meets outside its shared vertices or its common edge.
 */
template <class Triangle, class Position>
[[nodiscard]] inline bool
InvalidContact(const Triangle& first, const Triangle& second, const Position& position) {
    const auto& left  = first.vertices_;
    const auto& right = second.vertices_;

    /*
     * Each nondegenerate triangle has distinct handles. Encode matches in
     * three rows of three bits, retaining the last shared corner as origin
     * so the floating-point predicates see the same operand order.
     */
    const auto row = [&](auto v) -> unsigned {
        return (v == right[0]) | ((v == right[1]) << 1) | ((v == right[2]) << 2);
    };
    const auto     x = row(left[0]), y = row(left[1]), z = row(left[2]);
    const auto     matches = x | (y << 3) | (z << 6);
    const unsigned last    = matches ? std::bit_width(matches) - 1 : 0;
    const auto     commonA = last / 3, commonB = last % 3;
    const auto     origin = position(left[commonA]);
    if (matches & (matches - 1)) {
        const auto columns = x | y | z;
        if (columns == 7) {
            return true;
        }
        const unsigned otherA = !x ? 0 : (!y ? 1 : 2);
        const unsigned otherB = std::countr_zero(columns ^ 7u);

        /*
         * Noncoplanar faces meeting along the same edge share only that edge.
         * Coplanar faces must lie in opposite half planes of the shared line.
         */
        if (first.owner_ != second.owner_ &&
            (!(first.edges_ & (1u << otherA)) || !(second.edges_ & (1u << otherB)))) {
            return true;
        }
        const auto edge   = position(left[3 - commonA - otherA]) - origin;
        const auto p      = position(left[otherA]) - origin;
        const auto q      = position(right[otherB]) - origin;
        const auto normal = glm::cross(edge, p);
        if (glm::dot(normal, glm::cross(edge, q)) <= 0) {
            return false;
        }
        constexpr double kTolerance = 32 * std::numeric_limits<double>::epsilon();
        const auto       bound      = glm::dot(glm::abs(normal), glm::abs(q));
        return std::abs(glm::dot(normal, q)) <= kTolerance * bound;
    }

    if (!matches) {
        Positions  a, b;
        glm::dvec3 extent(0);
        for (unsigned i = 0; i < 3; ++i) {
            a[i]   = position(left[i]) - origin;
            b[i]   = position(right[i]) - origin;
            extent = glm::max(extent, glm::max(glm::abs(a[i]), glm::abs(b[i])));
        }
        return Overlaps(a, b, extent);
    }

    /*
     * A separating plane through the shared point certifies that the two
     * opposite edges are strictly on different sides. Adjacent fans often
     * satisfy this cheap test. Ambiguous pairs still need both segment tests.
     */
    const auto p = position(left[(commonA + 1) % 3]) - origin;
    const auto q = position(left[(commonA + 2) % 3]) - origin;
    const auto r = position(right[(commonB + 1) % 3]) - origin;
    const auto s = position(right[(commonB + 2) % 3]) - origin;
    const auto extent =
        glm::max(glm::max(glm::abs(p), glm::abs(q)), glm::max(glm::abs(r), glm::abs(s)));
    const auto axis = (p + q) - (r + s);
    const auto tolerance =
        32 * std::numeric_limits<double>::epsilon() * glm::dot(glm::abs(axis), extent);
    if (glm::dot(p, axis) > tolerance && glm::dot(q, axis) > tolerance &&
        glm::dot(r, axis) < -tolerance && glm::dot(s, axis) < -tolerance) {
        return false;
    }

    /*
     * For two convex triangles meeting at a single vertex, any additional
     * common ray reaches at least one opposite edge. Test those two segments
     * instead of masking the entire pair or shrinking the triangles.
     */
    const auto fan = [](unsigned index, const glm::dvec3& a, const glm::dvec3& b) {
        Positions points;
        points[index]           = glm::dvec3(0);
        points[(index + 1) % 3] = a;
        points[(index + 2) % 3] = b;
        return points;
    };
    return Overlaps({p, q, p}, fan(commonB, r, s), extent) ||
           Overlaps(fan(commonA, p, q), {r, s, r}, extent);
}

}

#endif
