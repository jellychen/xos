/**
 * @file glitch-sample.h
 * @brief GPU data for an active glitch burst or its weaker tail.
 */

#ifndef NXR_RENDER_POSTPROCESS_GLITCH_SAMPLE_H
#define NXR_RENDER_POSTPROCESS_GLITCH_SAMPLE_H

#include <array>
#include <memory>

namespace XOS::Nerion {

class Texture;

namespace Detail {

/**
 * @brief One pass worth of immutable displacement and scan controls.
 */
struct GlitchSample {
    /**
     * @brief Nearest-sampled map storing each random value in three UNORM byte channels.
     */
    std::shared_ptr<const Texture> displacement_;

    /**
     * @brief Amount, strip positions, angle, sample scale seed and two signed offsets.
     */
    std::array<float, 7> controls_;
};

}  // namespace Detail
}  // namespace XOS::Nerion
#endif
