/**
 * @file inflate.cc
 * @brief Expands the surface along each corner's local normal.
 */

#include "kernel.h"

namespace XOS::TS::Sculpter::Detail {

/**
 * @brief Expands the surface along each corner's local normal.
 * @param input Vertex measurements in the unreflected brush frame.
 * @return Displacement in local model units before reflection.
 */
glm::dvec3 Inflate(const Input& input) noexcept {
    const double gain = input.strength_ < 0.0 && input.tool_ == Tool::INFLATE ? 0.125 : 0.25;
    return input.vertex_normal_ * (gain * input.radius_ * input.strength_);
}

}
