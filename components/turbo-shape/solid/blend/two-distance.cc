/**
 * @file two-distance.cc
 * @brief Constructs the exact tangent conic for two planar contact distances.
 * @details C++20 adaptation of NVIDIA SMLib and SolidCore blend geometry. See solid/NOTICE.
 */

#include "curvature-section.h"

#include <cmath>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace Detail {

/**
 * @brief Constructs the rational conic tangent at independent contact points.
 * @param first First contact point.
 * @param second Second contact point.
 * @param n0 Unit normal at the first contact.
 * @param n1 Unit normal at the second contact.
 * @return Homogeneous controls or no value on a degenerate wedge.
 */
std::optional<std::array<glm::dvec4, 3>>
TangentConic(glm::dvec3 first, glm::dvec3 second, glm::dvec3 n0, glm::dvec3 n1) {
    const auto chord = second - first;
    if (glm::dot(n0, chord) < 0.) {
        n0 = -n0;
    }
    if (glm::dot(n1, -chord) < 0.) {
        n1 = -n1;
    }
    const auto direction = glm::cross(glm::cross(n0, n1), n0);
    const auto length    = glm::length(direction);
    if (!(length > 0.)) {
        return {};
    }
    const auto   tangent = direction / length;
    const double divisor = glm::dot(tangent, n1);
    const double weight  = std::sqrt(.5 * (1. + glm::dot(n0, n1)));
    if (!(divisor > 1.e-12 && weight > 0. && weight < 1.)) {
        return {};
    }
    const auto corner = first + tangent * (glm::dot(chord, n1) / divisor);
    return std::array<glm::dvec4, 3>{
        {{first, 1.}, {corner * weight, weight}, {second, 1.}}
    };
}

}

}
