/**
 * @file composite-pass.h
 * @brief Blend a completed view image into the parent target.
 */

#ifndef NXR_ADAPTER_COMPOSITE_PASS_H
#define NXR_ADAPTER_COMPOSITE_PASS_H

#include "../pixel-rect.h"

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
};

}  // namespace XOS::Nerion::Detail
#endif
