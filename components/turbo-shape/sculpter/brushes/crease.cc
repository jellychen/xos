/**
 * @file crease.cc
 * @brief Combines tangential pinching with a narrower signed groove.
 */

#include "kernel.h"

#include <cmath>

namespace XOS::TS::Sculpter::Detail {

/**
 * @brief Combines tangential pinching with a narrower signed groove.
 * @param input Vertex measurements in the unreflected brush frame.
 * @return Displacement in local model units before reflection.
 */
glm::dvec3 Crease(const Input& input) noexcept {
    /*
     * Inverting the relief keeps the sides pinched for a sharp ridge.
     */
    const auto   tangent = input.offset_ - input.normal_ * glm::dot(input.offset_, input.normal_);
    const double pinch   = input.tool_ == Tool::CREASE_SHARP ? 0.64 : 0.25;
    return -tangent * (pinch * input.pinch_) - Draw(input);
}

}
