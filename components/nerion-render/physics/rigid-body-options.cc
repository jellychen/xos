/**
 * @file rigid-body-options.cc
 * @brief Validate authored body settings before changing scene or solver state.
 */

#include "rigid-body-options.h"

#include <cmath>
#include <stdexcept>

namespace XOS::Nerion {

/**
 * @brief Throw std::invalid_argument if these values cannot configure a body.
 */
void RigidBodyOptions::Validate() const {
    if (motion_ != Motion::STATIC && motion_ != Motion::DYNAMIC && motion_ != Motion::KINEMATIC) {
        throw std::invalid_argument("Invalid physics motion type");
    }
    if (collision_group_ == 0 || !std::isfinite(friction_) || friction_ < 0 ||
        !std::isfinite(restitution_) || restitution_ < 0 || restitution_ > 1) {
        throw std::invalid_argument("Invalid friction, restitution, or collision group");
    }
    if (motion_ == Motion::DYNAMIC && (!std::isfinite(mass_) || mass_ <= 0)) {
        throw std::invalid_argument("Dynamic physics bodies require positive finite mass");
    }
    const auto isFraction = [](float value) {
        return std::isfinite(value) && value >= 0 && value <= 1;
    };
    if (!isFraction(linear_damping_) || !isFraction(angular_damping_)) {
        throw std::invalid_argument("Physics damping must be in the range [0, 1]");
    }
    if (!std::isfinite(ccd_motion_threshold_) || !std::isfinite(ccd_swept_sphere_radius_) ||
        ccd_motion_threshold_ < 0 || ccd_swept_sphere_radius_ < 0 ||
        (ccd_motion_threshold_ > 0 && ccd_swept_sphere_radius_ == 0)) {
        throw std::invalid_argument(
            "Continuous collision detection requires a positive sweep radius");
    }
}

}  // namespace XOS::Nerion
