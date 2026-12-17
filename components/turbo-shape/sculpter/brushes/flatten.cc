/**
 * @file flatten.cc
 * @brief Reduces signed height relative to the weighted local surface plane.
 */

#include "kernel.h"

namespace XOS::TS::Sculpter::Detail {

/**
 * @brief Reduces signed height relative to the weighted local surface plane.
 * @param input Vertex measurements in the unreflected brush frame.
 * @return Displacement in local model units before reflection.
 */
glm::dvec3 Flatten(const Input& input) noexcept {
    return -input.normal_ * (input.height_ * input.strength_);
}

}
