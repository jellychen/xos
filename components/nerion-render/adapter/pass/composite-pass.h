/**
 * @file composite-pass.h
 * @brief Blend a completed view image into the parent target.
 */

#ifndef NXR_RENDER_ADAPTER_COMPOSITE_PASS_H
#define NXR_RENDER_ADAPTER_COMPOSITE_PASS_H

#include "../pixel-rect.h"
#include "../../core/color.h"

#include <array>
#include <optional>

namespace XOS::Nerion::Detail {

/**
 * @brief Blend a completed view image into the parent target.
 */
struct CompositePass {
    /**
     * @brief Intermediate target containing the view's premultiplied image.
     */
    unsigned source_;

    /**
     * @brief Parent destination index in the frame target list.
     */
    unsigned target_;

    /**
     * @brief Target-local destination rectangle for the source image.
     */
    PixelRect destination_;

    /**
     * @brief Visible part of the destination, without remapping source coordinates.
     */
    PixelRect clip_;

    /**
     * @brief Luminance interpolation amount in [0, 1].
     */
    float grayscale_;

    /**
     * @brief Group opacity in [0, 1] applied once to the source image.
     */
    float opacity_;

    /**
     * @brief Add both premultiplied color and coverage instead of source-over blending.
     */
    bool accumulate_{};

    /**
     * @brief Initialize the whole destination before blending the first clipped layer.
     * @details Straight alpha in target color space, as for a separate ClearPass.
     */
    std::optional<Color> clear_{};

    /**
     * @brief Sample location relative to a pixel center, measured right and down.
     * @details Zero selects the ordinary composite. A jittered high-quality
     * sample reconstructs the camera footprint before additive accumulation.
     */
    std::array<float, 2> film_offset_{};
};

}  // namespace XOS::Nerion::Detail
#endif
