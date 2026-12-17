/**
 * @file draw.cc
 * @brief Raises the surface along the shared sculpt plane normal.
 */

#include "kernel.h"

namespace XOS::TS::Sculpter::Detail {

/**
 * @brief Raises the surface along the shared sculpt plane normal.
 * @param input Vertex measurements in the unreflected brush frame.
 * @return Displacement in local model units before reflection.
 */
glm::dvec3 Draw(const Input& input) noexcept {
    return input.normal_ * (input.radius_ * input.strength_);
}

}
