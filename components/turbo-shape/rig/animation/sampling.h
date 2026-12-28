/**
 * @file sampling.h
 * @brief Shares key validation and timing across pose and IK channels.
 */

#ifndef TS_RIG_ANIMATION_SAMPLING_H
#define TS_RIG_ANIMATION_SAMPLING_H

#include "interpolation.h"
#include "rig/pose/pose.h"

namespace XOS::TS::Rig::Detail {

/**
 * @brief Validates an authored timing mode.
 * @param mode User-supplied enum.
 * @return True if the sampler supports this curve.
 */
[[nodiscard]] bool ValidInterpolation(Interpolation mode) noexcept;

/**
 * @brief Computes eased time between distinct neighbors.
 * @param a Earlier key time.
 * @param b Later key time.
 * @param frame Interior sample time.
 * @param mode Interpolation leaving the earlier key.
 * @return Fraction from zero to one.
 */
[[nodiscard]] double Fraction(double a, double b, double frame, Interpolation mode) noexcept;

/**
 * @brief Resolves the authored rotation into a unit quaternion.
 * @param pose Previously validated local channels.
 * @return Explicit quaternion or rotation built from XYZ angles.
 */
[[nodiscard]] glm::dquat Rotation(const Pose& pose) noexcept;

}

#endif
