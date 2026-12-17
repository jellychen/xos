/**
 * @file smooth.cc
 * @brief Applies a simultaneous one-ring Laplacian relaxation step.
 */

#include "kernel.h"

namespace XOS::TS::Sculpter::Detail {

/**
 * @brief Applies a simultaneous one-ring Laplacian relaxation step.
 * @param input Vertex measurements in the unreflected brush frame.
 * @return Displacement in local model units before reflection.
 */
glm::dvec3 Smooth(const Input& input) noexcept {
    return input.relaxation_ * input.strength_;
}

}
