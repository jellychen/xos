/**
 * @file corner-tools.h
 * @brief Shares the original length tolerance between planning and endpoint ownership.
 * @details Adapted from SolidCore vertex_chamfer. See solid/NOTICE.
 */

#ifndef TS_SOLID_BLEND_CORNER_TOOLS_H
#define TS_SOLID_BLEND_CORNER_TOOLS_H

#include <algorithm>
#include <limits>
#include <glm/common.hpp>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Bounds length roundoff by the coordinate scale along the actual edge.
 * @param a Selected corner.
 * @param b Other endpoint.
 * @param length Nonzero edge length.
 * @return Projected slack, capped to prevent absorbing a short edge.
 */
[[nodiscard]] inline double CornerLengthSlack(glm::dvec3 a, glm::dvec3 b, double length) noexcept {
    const auto magnitude = glm::max(glm::abs(a), glm::abs(b));
    const auto scale     = std::max(length, glm::dot(glm::abs(b - a), magnitude) / length);
    return std::min(64. * std::numeric_limits<double>::epsilon() * scale, 1.e-7 * length);
}

}

#endif
