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
    if (input.tool_ == Tool::PINCH) {
        const auto   direction = input.drag_ - input.normal_ * glm::dot(input.drag_, input.normal_);
        const double length    = glm::length(direction);
        if (length <= 1.e-10 * input.radius_) {
            return glm::dvec3(0.0);
        }
        const auto axis = direction / length;
        return (axis * glm::dot(input.offset_, axis) - input.offset_) * input.strength_;
    }
    const auto tangent = input.offset_ - input.normal_ * glm::dot(input.offset_, input.normal_);
    return -tangent * input.strength_;
}

}
