/**
 * @file host-angle.h
 * @brief Evaluate paired host trigonometric samples in Warp CPU mode.
 */

#ifndef PARALLIX_CORE_HOST_ANGLE_H
#define PARALLIX_CORE_HOST_ANGLE_H

#include <array>
#include <cmath>
#include <cstddef>

namespace XOS::Parallix::Detail {

/**
 * @brief Scalar sine or cosine emitted as part of a paired angular sample.
 */
inline constexpr std::size_t kPairedAngle = 1;

/**
 * @brief Mark a binary64 sine or cosine call whose reduction is shared by both projections.
 */
inline constexpr std::size_t kPairedDoubleAngle = 1u << 16;

/**
 * @brief Evaluate the two projections with the host sampler's rounding.
 * @param angle Angle in radians.
 * @return Cosine followed by sine.
 */
[[nodiscard]] inline std::array<float, 2> HostAngle(float angle) noexcept {
#if defined(__APPLE__)
    /*
     * Apple libm uses a distinct reduction for paired trigonometric calls.
     */
    float sine, cosine;
    __sincosf(angle, &sine, &cosine);
    return {cosine, sine};
#else
    return {std::cos(angle), std::sin(angle)};
#endif
}
}  // namespace XOS::Parallix::Detail

#endif
