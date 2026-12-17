/**
 * @file scrape.cc
 * @brief Trims peaks toward the plane and fills valleys when inverted.
 */

#include "kernel.h"

#include <cmath>

namespace XOS::TS::Sculpter::Detail {

/**
 * @brief Trims peaks toward the plane and fills valleys when inverted.
 * @param input Vertex measurements in the unreflected brush frame.
 * @return Displacement in local model units before reflection.
 */
glm::dvec3 Scrape(const Input& input) noexcept {
    if (input.height_ * input.strength_ <= 0.0) {
        return glm::dvec3(0.0);
    }
    return -input.normal_ * (input.height_ * std::abs(input.strength_));
}

}
