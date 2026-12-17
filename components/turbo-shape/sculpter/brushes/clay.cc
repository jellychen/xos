/**
 * @file clay.cc
 * @brief Accumulates material toward an offset plane without moving existing peaks.
 */

#include "kernel.h"

#include <cmath>

namespace XOS::TS::Sculpter::Detail {

/**
 * @brief Accumulates material toward an offset plane without moving existing peaks.
 * @param input Vertex measurements in the unreflected brush frame.
 * @return Displacement in local model units before reflection.
 */
glm::dvec3 Clay(const Input& input) noexcept {
    /*
     * An inverted stroke cuts only the part above its lowered target.
     */
    const double gap = std::copysign(0.1 * input.radius_, input.strength_) - input.height_;
    if (gap * input.strength_ <= 0.0) {
        return glm::dvec3(0.0);
    }
    return input.normal_ * (gap * std::abs(input.strength_));
}

}
