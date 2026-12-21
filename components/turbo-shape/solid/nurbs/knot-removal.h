/**
 * @file knot-removal.h
 * @brief Shares the SMLib inverse knot insertion with the bounded joint editor.
 * @details C++20 adaptation of NVIDIA USD BRep v1.0.1 SMLib. See solid/NOTICE.
 */

#ifndef TS_SOLID_NURBS_KNOT_REMOVAL_H
#define TS_SOLID_NURBS_KNOT_REMOVAL_H

#include <array>
#include <span>
#include <glm/vec4.hpp>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Inverts one insertion before the joint editor measures Cartesian motion.
 * @param knots Original active knot prefix.
 * @param poles Original controls with both adjacent supports present.
 * @param degree Original degree through sixteen.
 * @param index Last copy of the selected knot.
 * @param copies Current multiplicity.
 * @param polynomial Whether the original curve omits projective weights.
 * @param trial Receives the compacted local controls with both neighbors.
 * @return False for weights outside the SMLib range.
 */
[[nodiscard]] bool InvertKnot(
    std::span<const double>     knots,
    std::span<const glm::dvec4> poles,
    unsigned                    degree,
    std::size_t                 index,
    unsigned                    copies,
    bool                        polynomial,
    std::array<glm::dvec4, 18>& trial) noexcept;

}

#endif
