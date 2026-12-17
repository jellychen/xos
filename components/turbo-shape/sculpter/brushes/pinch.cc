/**
 * @file pinch.cc
 * @brief Contracts only the tangential part of the vector to the hit.
 */

#include "kernel.h"

namespace XOS::TS::Sculpter::Detail {

/**
 * @brief Contracts only the tangential part of the vector to the hit.
 * @param input Vertex measurements in the unreflected brush frame.
 * @return Displacement in local model units before reflection.
 */
glm::dvec3 Pinch(const Input& input) noexcept {
    const auto tangent = input.offset_ - input.normal_ * glm::dot(input.offset_, input.normal_);
    return -tangent * input.strength_;
}

}
