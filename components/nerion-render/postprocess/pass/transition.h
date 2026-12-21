/**
 * @file transition.h
 * @brief Fullscreen replacement mixing two completed layers before parent composition.
 */

#ifndef NXR_RENDER_POSTPROCESS_TRANSITION_H
#define NXR_RENDER_POSTPROCESS_TRANSITION_H

#include <array>
#include <memory>
#include <optional>

namespace XOS::Nerion {

class Texture;

namespace Detail {

/**
 * @brief Sample the two isolated layer images and an optional red-channel transition mask.
 */
struct TransitionPass {
    /**
     * @brief Starting color attachment at progress zero.
     */
    unsigned source_;

    /**
     * @brief Ending color attachment at progress one.
     */
    unsigned to_;

    /**
     * @brief Destination attachment. It must be distinct from both inputs.
     */
    unsigned target_;

    /**
     * @brief Optional immutable mask used by a wipe.
     */
    std::shared_ptr<const Texture> mask_;

    /**
     * @brief Wipe progress, band width, wipe enable and geometry coverage operation.
     * @details Geometry coverage uses +1 for inside and -1 for outside. Values 2 and 3
     * update only covered stencil bits to one or zero. For an update, X inverts the old bits.
     */
    std::array<float, 4> controls_;

    /**
     * @brief Optional coverage texture rasterized by this frame's mask scene.
     */
    std::optional<unsigned> coverage_{};
};

}  // namespace Detail
}  // namespace XOS::Nerion
#endif
