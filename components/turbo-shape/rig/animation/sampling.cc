/**
 * @file sampling.cc
 * @brief Samples authored channels in either playback direction.
 */

#include "sampling.h"

#include <cmath>

namespace XOS::TS::Rig::Detail {

/**
 * @brief Recognizes the available timing curves.
 * @param mode Input mode.
 * @return True for any defined option.
 */
bool ValidInterpolation(Interpolation mode) noexcept {
    return mode == Interpolation::STEP || mode == Interpolation::LINEAR ||
           mode == Interpolation::SMOOTH;
}

/**
 * @brief Computes a normalized time even if opposite finite endpoints overflow on subtraction.
 * @param a Lower frame.
 * @param b Upper frame.
 * @param frame Sample between the two.
 * @param mode Left key timing mode.
 * @return Mapped time in the unit interval.
 */
double Fraction(double a, double b, double frame, Interpolation mode) noexcept {
    if (mode == Interpolation::STEP) {
        return 0;
    }
    const auto length = b - a;
    const auto t      = std::isfinite(length) ? (frame - a) / length
                                              : (0.5 * frame - 0.5 * a) / (0.5 * b - 0.5 * a);
    return mode == Interpolation::SMOOTH ? t * t * (3 - 2 * t) : t;
}

/**
 * @brief Selects the rotation source without converting a quaternion through Euler angles.
 * @param pose Valid local channels.
 * @return Normalized local rotation.
 */
glm::dquat Rotation(const Pose& pose) noexcept {
    return pose.quaternion_ ? glm::normalize(*pose.quaternion_) : glm::dquat(pose.rotation_);
}

}
