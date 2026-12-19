/**
 * @file edge-parameter.h
 * @brief Shared projection for attributes on split edges and interactive rails.
 */

#ifndef TS_SURFACE_ALGORITHMS_EDGE_PARAMETER_H
#define TS_SURFACE_ALGORITHMS_EDGE_PARAMETER_H

#include "base/math/vector.h"

#include <algorithm>

namespace XOS::TS::Surface::Detail {

/**
 * @brief Projects the stored coordinate so attributes follow even a rounded midpoint.
 * @param from Start of the oriented edge.
 * @param to End of the oriented edge.
 * @param point Actual position after interpolation.
 * @return Clamped fraction, or one half for coincident endpoints.
 */
inline double EdgeParameter(const glm::vec3& from, const glm::vec3& to, const glm::vec3& point) {
    const glm::dvec3 start(from);
    const auto       direction = glm::dvec3(to) - start;
    const auto       squared   = glm::dot(direction, direction);
    const auto       delta     = glm::dvec3(point) - start;
    return squared > 0 ? std::clamp(glm::dot(delta, direction) / squared, 0., 1.) : .5;
}

}

#endif
