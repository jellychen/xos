/**
 * @file interpolation.h
 * @brief Specifies the timing curve leaving a keyframe.
 */

#ifndef TS_RIG_ANIMATION_INTERPOLATION_H
#define TS_RIG_ANIMATION_INTERPOLATION_H

#include <cstdint>

namespace XOS::TS::Rig {

/**
 * @brief Timing of an interval, stored on its left key.
 */
enum class Interpolation : uint8_t {
    /**
     * @brief Constant velocity in channel space.
     */
    LINEAR,

    /**
     * @brief Keep the left value until the next key.
     */
    STEP,

    /**
     * @brief Cubic ease with zero velocity at both endpoints.
     */
    SMOOTH
};

}

#endif
