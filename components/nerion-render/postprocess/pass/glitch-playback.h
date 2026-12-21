/**
 * @file glitch-playback.h
 * @brief Own the playback cursor of one Three.js-style glitch stage.
 */

#ifndef NXR_RENDER_POSTPROCESS_GLITCH_PLAYBACK_H
#define NXR_RENDER_POSTPROCESS_GLITCH_PLAYBACK_H

#include "glitch-sample.h"
#include "../glitch-options.h"

#include <optional>

namespace XOS::Nerion::Detail {

/**
 * @brief Advance a glitch sequence independently of the source image size or GPU backend.
 */
class GlitchPlayback final {
public:

    /**
     * @brief Record the next frame's random controls, producing nothing during bypass.
     * @param options Configuration for the current composition.
     * @return Immutable GPU data when this composition should render an active glitch.
     */
    [[nodiscard]] std::optional<GlitchSample> Advance(const GlitchOptions& options);

private:

    /**
     * @brief Rebuild the displacement map and restart the first burst for a new map or seed.
     * @param options Requested map dimensions and initial random state.
     */
    void Initialize(const GlitchOptions& options);

    /**
     * @brief Advance the deterministic random generator by one sample.
     * @return An exactly representable fraction in [0, 1).
     */
    [[nodiscard]] double Random() noexcept;

    /**
     * @brief Generate a fresh burst interval after the map and after each strong frame.
     * @return A composition count in the inclusive reference interval of 120 to 240.
     */
    [[nodiscard]] unsigned NextInterval() noexcept;

    /**
     * @brief Seed and dimensions for the current immutable displacement map.
     */
    GlitchOptions map_options_;

    /**
     * @brief Current displacement resource, shared when the compositor stages the next cursor.
     */
    std::shared_ptr<const Texture> displacement_;

    /**
     * @brief State advanced once for every height-map and timeline sample.
     */
    std::uint32_t random_{};

    /**
     * @brief Offset from the last strong burst and number of frames until the next one.
     */
    unsigned frame_{}, interval_{};
};

}  // namespace XOS::Nerion::Detail
#endif
