/**
 * @file quad-split.cc
 * @brief Resolves spatially folded quads and exceptional coordinate scales in double precision.
 */

#include "quad-split.h"

#include <algorithm>
#include <limits>

namespace XOS::TS::Detail {

/**
 * @brief Selects an embedded triangle pair, distinguishing a spatial fold from a planar crossing.
 * @param a First control corner.
 * @param b Second control corner.
 * @param c Third control corner.
 * @param d Fourth control corner.
 * @param loop Four source indices in perimeter order.
 * @param output Six available index slots, untouched when no split is possible.
 * @return Six for a full split, three for a collapsed side or zero for an invalid ring.
 */
int SplitSpatialQuad(
    const glm::dvec3& a,
    const glm::dvec3& b,
    const glm::dvec3& c,
    const glm::dvec3& d,
    const uint32_t*   loop,
    uint32_t*         output) noexcept {
    /*
     * Scale all three offsets by one power of two. The same predicate then handles
     * both tiny float inputs and large coordinates whose squared areas overflow.
     */
    auto       u = b - a, v = c - a, w = d - a;
    const auto bounds  = glm::max(glm::abs(u), glm::max(glm::abs(v), glm::abs(w)));
    const auto largest = std::max({bounds.x, bounds.y, bounds.z});
    if (!(largest > 0) || !std::isfinite(largest)) {
        return 0;
    }
    const int exponent = std::ilogb(largest);
    for (int axis = 0; axis < 3; ++axis) {
        u[axis] = std::scalbn(u[axis], -exponent);
        v[axis] = std::scalbn(v[axis], -exponent);
        w[axis] = std::scalbn(w[axis], -exponent);
    }

    const auto abc = glm::cross(u, v), acd = glm::cross(v, w);
    const auto abd = glm::cross(u, w), bcd = glm::cross(v - u, w - u);
    const auto left = glm::dot(abc, abc), right = glm::dot(acd, acd);
    const auto front = glm::dot(abd, abd), back = glm::dot(bcd, bcd);
    const auto ac = glm::dot(abc, acd), bd = glm::dot(abd, bcd);
    const bool validAC = left > 0 && right > 0;
    const bool validBD = front > 0 && back > 0;
    bool       useAC   = validAC && ac >= 0;
    if (useAC && validBD && bd >= 0) {
        useAC = left + right <= front + back;
    } else if (!useAC && !(validBD && bd >= 0)) {
        if (!validAC || !validBD) {
            /*
             * Retain the historical single triangle for one repeated endpoint.
             * Full mesh consumers require six indices and reject this partial face.
             */
            if (a == b || b == c || c == d || d == a) {
                if (left > 0 || right > 0) {
                    output[0] = loop[0];
                    output[1] = loop[left > 0 ? 1 : 2];
                    output[2] = loop[left > 0 ? 2 : 3];
                    return 3;
                }
            }
            return 0;
        }

        /*
         * Opposing normals alone do not imply a bow tie. A nonzero oriented
         * tetrahedral volume proves that opposite edges cannot intersect and
         * that the two triangles meet only on their shared diagonal. Bound the
         * roundoff using the six unsigned terms of the scalar triple product.
         */
        const auto terms = glm::abs(w.x) * (std::abs(u.y * v.z) + std::abs(u.z * v.y)) +
                           glm::abs(w.y) * (std::abs(u.z * v.x) + std::abs(u.x * v.z)) +
                           glm::abs(w.z) * (std::abs(u.x * v.y) + std::abs(u.y * v.x));
        constexpr double kError = 32 * std::numeric_limits<double>::epsilon();
        if (!(std::abs(glm::dot(abc, w)) > kError * terms)) {
            return 0;
        }

        /*
         * Both diagonals are embedded. Prefer the smaller change of unit normal.
         * Use the same physical diagonal under loop rotation when folds tie.
         */
        const double cosineAC = ac / (std::sqrt(left) * std::sqrt(right));
        const double cosineBD = bd / (std::sqrt(front) * std::sqrt(back));
        useAC = cosineAC == cosineBD ? std::min(loop[0], loop[2]) < std::min(loop[1], loop[3])
                                     : cosineAC > cosineBD;
    }

    output[0] = loop[0];
    output[1] = loop[1];
    output[2] = loop[useAC ? 2 : 3];
    output[3] = loop[useAC ? 0 : 1];
    output[4] = loop[2];
    output[5] = loop[3];
    return 6;
}

}
