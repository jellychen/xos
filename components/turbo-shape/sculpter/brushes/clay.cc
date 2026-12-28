/**
 * @file clay.cc
 * @brief Moves material toward a signed plane through the contact.
 */

#include "kernel.h"

#include <cmath>

namespace XOS::TS::Sculpter::Detail {

/**
 * @brief Moves material toward a signed plane through the contact.
 * @param input Vertex measurements in the unreflected brush frame.
 * @return Displacement in local model units before reflection.
 */
glm::dvec3 Clay(const Input& input) noexcept {
    /*
     * Lift toward the offset plane through the cursor. The inverse stroke
     * targets the opposite side of that plane, including existing peaks.
     */
    const double gap = std::copysign(0.4 * input.radius_, input.strength_) -
                       glm::dot(input.normal_, input.offset_);
    return input.normal_ * (gap * std::abs(input.strength_));
}

}
