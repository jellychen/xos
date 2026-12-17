/**
 * @file quad-split.h
 * @brief Selects a consistent quad diagonal by signed coherence and squared triangle areas.
 */

#ifndef TS_TESSELLATION_QUAD_SPLIT_H
#define TS_TESSELLATION_QUAD_SPLIT_H

#include <cmath>
#include <cstdint>

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>

namespace XOS::TS::Detail {

/**
 * @brief Chooses a diagonal without testing whether the polygon is a valid modeling face.
 * @param a First control point.
 * @param b Second control point.
 * @param c Third control point.
 * @param d Fourth control point.
 * @return True for AC, false for BD. Both choices emit exactly two triangles.
 */
template <class Vector>
[[nodiscard]] inline bool
DirectDiagonal(const Vector& a, const Vector& b, const Vector& c, const Vector& d) noexcept {
    const auto ab = b - a, ac = c - a, ad = d - a;
    const auto abc = glm::cross(ab, ac), acd = glm::cross(ac, ad);
    const auto abd = glm::cross(ab, ad), bcd = glm::cross(c - b, d - b);
    const auto costAC = glm::dot(abc, abc) + glm::dot(acd, acd);
    const auto costBD = glm::dot(abd, abd) + glm::dot(bcd, bcd);
    if constexpr (sizeof(a.x) < sizeof(double)) {
        if (!std::isfinite(costAC + costBD) || costAC + costBD == 0) {
            return DirectDiagonal(glm::dvec3(a), glm::dvec3(b), glm::dvec3(c), glm::dvec3(d));
        }
    }
    const bool useAC     = costAC <= costBD;
    const auto alignment = useAC ? glm::dot(abc, acd) : glm::dot(abd, bcd);
    if (alignment > 0) {
        return useAC;
    }
    const auto other = useAC ? glm::dot(abd, bcd) : glm::dot(abc, acd);
    if (other >= 0) {
        return other == 0 ? useAC : !useAC;
    }

    /*
     * A strongly bent quad still gets two triangles. Prefer the smaller normal
     * rotation, avoiding square roots in the common path.
     */
    const double acLength = std::sqrt(double(glm::dot(abc, abc)) * glm::dot(acd, acd));
    const double bdLength = std::sqrt(double(glm::dot(abd, abd)) * glm::dot(bcd, bcd));
    return glm::dot(abc, acd) * bdLength >= glm::dot(abd, bcd) * acLength;
}

/**
 * @brief Resolves ambiguous and extreme-scale quads using a spatial volume predicate.
 * @param a First point.
 * @param b Second point.
 * @param c Third point.
 * @param d Fourth point.
 * @param loop Four source indices in boundary order.
 * @param output Destination for up to two triangles.
 * @return Number of written indices. A full quad requires six.
 */
[[nodiscard]] int SplitSpatialQuad(
    const glm::dvec3& a,
    const glm::dvec3& b,
    const glm::dvec3& c,
    const glm::dvec3& d,
    const uint32_t*   loop,
    uint32_t*         output) noexcept;

/**
 * @brief Chooses the lower squared-area sum, switching diagonals for a concave corner.
 * @param a First point.
 * @param b Second point.
 * @param c Third point.
 * @param d Fourth point.
 * @param loop Four source vertex indices in perimeter order.
 * @param output Six writable slots for the ordered triangle indices.
 * @return Number of written indices. A full quad requires six.
 */
template <class Vector>
inline int SplitQuad(
    const Vector&   a,
    const Vector&   b,
    const Vector&   c,
    const Vector&   d,
    const uint32_t* loop,
    uint32_t*       output) noexcept {
    const auto ab = b - a, ac = c - a, ad = d - a;
    const auto abc = glm::cross(ab, ac), acd = glm::cross(ac, ad);
    const auto abd = glm::cross(ab, ad), bcd = glm::cross(c - b, d - b);
    const auto left = glm::dot(abc, abc), right = glm::dot(acd, acd);
    const auto front = glm::dot(abd, abd), back = glm::dot(bcd, bcd);
    const auto costAC = left + right, costBD = front + back;
    /*
     * Keep the original diagonal policy on the ordinary path. A folded polygon
     * may have opposing face normals for both splits and needs a spatial test.
     */
    bool useAC     = costAC <= costBD;
    auto alignment = useAC ? glm::dot(abc, acd) : glm::dot(abd, bcd);
    if (alignment < 0) {
        useAC     = !useAC;
        alignment = useAC ? glm::dot(abc, acd) : glm::dot(abd, bcd);
    }
    if (!(alignment >= 0) || !std::isfinite(costAC) || !std::isfinite(costBD) ||
        !(useAC ? left > 0 && right > 0 : front > 0 && back > 0)) {
        return SplitSpatialQuad(
            glm::dvec3(a), glm::dvec3(b), glm::dvec3(c), glm::dvec3(d), loop, output);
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

#endif
