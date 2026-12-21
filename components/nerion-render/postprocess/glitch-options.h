/**
 * @file glitch-options.h
 * @brief Controls the displacement texture and timing of a digital glitch effect.
 */

#ifndef NXR_RENDER_POSTPROCESS_GLITCH_OPTIONS_H
#define NXR_RENDER_POSTPROCESS_GLITCH_OPTIONS_H

#include <cstdint>

namespace XOS::Nerion {

/**
 * @brief Settings for PostEffect::Glitch. Each stack position plays its own sequence.
 */
struct GlitchOptions {
    /**
     * @brief Apply the strongest displacement on every composition.
     */
    bool go_wild_{};

    /**
     * @brief Width and height of the immutable nearest-sampled displacement map, in [1, 512].
     */
    unsigned displacement_size_{64};

    /**
     * @brief Initial random state for repeatable playback and captures.
     */
    std::uint32_t seed_{0x853c49e6u};
};

}  // namespace XOS::Nerion
#endif
