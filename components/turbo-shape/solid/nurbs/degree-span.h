/**
 * @file degree-span.h
 * @brief Shares clamping checks and right knot insertions between changes of degree.
 * @details C++20 adaptation of NVIDIA USD BRep v1.0.1 SMLib. See solid/NOTICE.
 */

#ifndef TS_SOLID_NURBS_DEGREE_SPAN_H
#define TS_SOLID_NURBS_DEGREE_SPAN_H

#include "basis.h"

#include <glm/vec4.hpp>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Bounded homogeneous scratch polygon through degree sixteen.
 */
using DegreePolygon = std::array<glm::dvec4, 17>;

/**
 * @brief Counts nonempty spans after the clamping and continuity checks.
 * @param basis Source knot space.
 * @return Span count, or zero if the selected direction is invalid.
 */
[[nodiscard]] inline std::size_t DegreeSpanCount(const Basis& basis) noexcept {
    const auto knots = basis.Knots();
    const auto p     = basis.Degree();
    if (knots.front() != knots[p] || knots.back() != knots[basis.Count()]) {
        return 0;
    }
    std::size_t count = 1;
    for (std::size_t i = p + 1; i < basis.Count(); ++i) {
        if (knots[i] == knots[i - p]) {
            return 0;
        }
        count += knots[i] != knots[i - 1];
    }
    return count;
}

/**
 * @brief Separates one Bezier interval by repeated right knot insertion.
 * @param knots Source knot sequence.
 * @param a Final index of the left knot.
 * @param b Final index of the right knot.
 * @param p Source degree.
 * @param missing Insertions needed to reach multiplicity p.
 * @param current Polygon updated in descending index order.
 * @param next Leading poles saved for the next interval.
 */
inline void SeparateDegreeSpan(
    std::span<const double> knots,
    std::size_t             a,
    std::size_t             b,
    unsigned                p,
    unsigned                missing,
    DegreePolygon&          current,
    DegreePolygon&          next) noexcept {
    const double           width = knots[b] - knots[a];
    std::array<double, 16> weights;
    for (unsigned i = 0; i < missing; ++i) {
        weights[i] = width / (knots[a + p - missing + 1 + i] - knots[a]);
    }
    for (auto remaining = missing; remaining > 0; --remaining) {
        const auto begin = p - remaining + 1;
        for (auto i = p; i >= begin; --i) {
            const auto w = weights[i - begin];
            current[i]   = w * current[i] + (1. - w) * current[i - 1];
        }
        next[remaining - 1] = current[p];
    }
}

/**
 * @brief Checks the existing positive input weight contract and detects polynomial data.
 * @param controls Complete source polygon or tensor.
 * @param polynomial Receives true when all weights are exactly one.
 * @return False for a nonpositive weight.
 */
[[nodiscard]] inline bool DegreeWeights(
    std::span<const glm::dvec4> controls,
    bool&                       polynomial) noexcept {
    polynomial = true;
    for (const auto& h : controls) {
        if (!(h.w > 0.)) {
            return false;
        }
        polynomial &= h.w == 1.;
    }
    return true;
}

}

#endif
