/**
 * @file grab.cc
 * @brief Moves a frozen stroke footprint using the absolute drag vector.
 */

#include "kernel.h"

namespace XOS::TS::Sculpter::Detail {

/**
 * @brief Moves a frozen stroke footprint using the absolute drag vector.
 * @param input Vertex measurements in the unreflected brush frame.
 * @return Displacement in local model units before reflection.
 */
glm::dvec3 Grab(const Input& input) noexcept {
    return input.drag_ * input.strength_;
}

}
