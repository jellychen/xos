/**
 * @file morph-channel.h
 * @brief Defines a piecewise-linear morph control over contiguous geometry targets.
 */

#ifndef NXR_RENDER_SCENE_MORPH_CHANNEL_H
#define NXR_RENDER_SCENE_MORPH_CHANNEL_H

#include <cstddef>
#include <vector>

namespace XOS::Nerion {

/**
 * @brief Interpolate authored in-between shapes on either side of the neutral pose.
 * @details The last target's weight slot controls the channel. Earlier slots can also supply
 * independent relative weights. A threshold of 1 corresponds to 100% authored weight.
 */
struct MorphChannel {
    /**
     * @brief Geometry index of the first shape, ordered by increasing threshold.
     */
    std::size_t first_target_{};

    /**
     * @brief Strictly increasing nonzero channel weights at which each shape is reached.
     */
    std::vector<float> thresholds_;
};

}  // namespace XOS::Nerion
#endif
