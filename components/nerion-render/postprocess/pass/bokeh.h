/**
 * @file bokeh.h
 * @brief Fullscreen depth-of-field operation with independent color and depth inputs.
 */

#ifndef NXR_RENDER_POSTPROCESS_BOKEH_H
#define NXR_RENDER_POSTPROCESS_BOKEH_H

#include "depth-projection.h"
#include "../post-effect.h"
#include "../../core/pixel-size.h"

#include <array>

namespace XOS::Nerion::Detail {

/**
 * @brief Read color from the previous effect and depth from the original 3D draw.
 */
struct BokehPass {
    /**
     * @brief Color input index in the frame's attachment table.
     */
    unsigned source_;

    /**
     * @brief Scratch destination, distinct from both inputs.
     */
    unsigned target_;

    /**
     * @brief Attachment index of the SceneView's stored native depth.
     */
    unsigned depth_;

    /**
     * @brief Camera used to paint the depth image.
     */
    DepthProjection projection_;

    /**
     * @brief User controls for the blur around the focal plane.
     */
    PostEffect effect_;

    /**
     * @brief Pack lens and projection parameters into two four-float shader vectors.
     * @param size Physical extent of the effect.
     * @return Lens controls followed by the projection and the width in pixels.
     */
    [[nodiscard]] std::array<float, 8> Controls(PixelSize size) const noexcept {
        return {
            effect_.parameters_[0],
            effect_.parameters_[1],
            effect_.parameters_[2],
            static_cast<float>(size.width_) / size.height_,
            projection_.near_plane_,
            projection_.far_plane_,
            projection_.orthographic_ ? 1.0f : 0.0f,
            static_cast<float>(size.width_)};
    }
};

}  // namespace XOS::Nerion::Detail
#endif
