/**
 * @file skia-pass.h
 * @brief Describes a Skia layer to paint before its texture is used by the compositor.
 */

#ifndef NXR_RENDER_ADAPTER_SKIA_PASS_H
#define NXR_RENDER_ADAPTER_SKIA_PASS_H

#include "../../view/skia-painter.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Maps a renderer-owned color target to the Skia callback's logical coordinates.
 */
struct SkiaPass {
    /**
     * @brief Dedicated offscreen color slot in the frame.
     */
    unsigned target_;

    /**
     * @brief Painter borrowed during synchronous frame submission.
     */
    const SkiaPainter* painter_;

    /**
     * @brief Physical pixels per logical pixel.
     */
    float pixel_ratio_;

    /**
     * @brief X offset from the snapped attachment origin to the logical origin, in pixels.
     */
    float origin_x_;

    /**
     * @brief Y offset from the snapped attachment origin to the logical origin, in pixels.
     */
    float origin_y_;
};

}  // namespace XOS::Nerion::Detail
#endif
