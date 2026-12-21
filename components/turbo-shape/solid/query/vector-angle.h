/**
 * @file vector-angle.h
 * @brief Measures the angle between nonzero spatial directions.
 * @details C++20 adaptation of NVIDIA USD BRep v1.0.1 SMLib. See solid/NOTICE.
 */

#ifndef TS_SOLID_QUERY_VECTOR_ANGLE_H
#define TS_SOLID_QUERY_VECTOR_ANGLE_H

#include <algorithm>
#include <cmath>
#include <numbers>

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Measures the angle between two nonzero vectors.
 * @param a First vector.
 * @param b Second vector.
 * @return Unsigned angle in radians.
 */
[[nodiscard]] inline double VectorAngle(glm::dvec3 a, glm::dvec3 b) noexcept {
    const double dot = glm::dot(a, b), u = glm::dot(a, a), v = glm::dot(b, b);
    const double square = dot * dot / u / v;
    if (square < .81) {
        return std::acos((dot < 0. ? -1. : 1.) * std::sqrt(square));
    }
    const auto   cross = glm::cross(a, b);
    const double angle = std::asin(std::min(1., std::sqrt(glm::dot(cross, cross) / u / v)));
    return dot < 0. ? std::numbers::pi - angle : angle;
}

}

#endif
