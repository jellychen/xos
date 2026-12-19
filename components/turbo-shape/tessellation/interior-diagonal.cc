/**
 * @file interior-diagonal.cc
 * @brief Constrains polygon splits to chords that partition the input disk.
 */

#include "interior-diagonal.h"

#include "planar-projection.h"

#include <algorithm>

#include <glm/geometric.hpp>

namespace XOS::TS::Detail {

namespace {

/**
 * @brief Computes the signed doubled area in a common planar projection.
 * @param a First endpoint.
 * @param b Second endpoint.
 * @param c Test point.
 * @return Positive on the left side of the directed segment.
 */
double Turn(const Projected& a, const Projected& b, const Projected& c) {
    return (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]);
}

}

/**
 * @brief Excludes boundary crossings before using a winding number to choose the interior.
 * @param ring Simple oriented polygon in model coordinates.
 * @param a First corner index.
 * @param b Second corner index.
 * @return True if the chord divides one polygon into two nonempty disks.
 */
bool InteriorDiagonal(std::span<const glm::dvec3> ring, size_t a, size_t b) {
    const size_t n = ring.size();
    if (n < 4 || a >= n || b >= n || a == b || (a + 1) % n == b || (b + 1) % n == a) {
        return false;
    }
    glm::dvec3 normal(0);
    for (size_t i = 2; i < n; ++i) {
        normal += glm::cross(ring[i - 1] - ring[0], ring[i] - ring[0]);
    }
    const int  axis = ProjectionAxis(normal);
    const auto x = Project2D(ring[a], axis), y = Project2D(ring[b], axis);
    if (x == y) {
        return false;
    }
    const Projected middle{(x[0] + y[0]) * .5, (x[1] + y[1]) * .5};
    int             winding = 0;
    for (size_t i = 0; i < n; ++i) {
        const size_t j = (i + 1) % n;
        const auto   p = Project2D(ring[i], axis), q = Project2D(ring[j], axis);
        const auto   u = Turn(x, y, p), v = Turn(x, y, q);

        /*
         * An intermediate collinear corner would create a T-junction,
         * including when its incident edge shares a chord endpoint.
         */
        if (i != a && i != b && u == 0 &&
            (p[0] - x[0]) * (p[0] - y[0]) + (p[1] - x[1]) * (p[1] - y[1]) <= 0) {
            return false;
        }
        if (i != a && i != b && j != a && j != b && ((u < 0 && v > 0) || (u > 0 && v < 0)) &&
            Turn(p, q, x) * Turn(p, q, y) <= 0) {
            return false;
        }
        if (p[1] <= middle[1] && q[1] > middle[1] && Turn(p, q, middle) > 0) {
            ++winding;
        } else if (q[1] <= middle[1] && p[1] > middle[1] && Turn(p, q, middle) < 0) {
            --winding;
        }
    }
    return winding != 0;
}

}
