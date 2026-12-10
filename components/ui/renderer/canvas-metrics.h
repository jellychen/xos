/**
 * @file canvas-metrics.h
 * @brief Describes the logical and physical geometry of a Skia drawing view.
 */

#ifndef NXR_UI_RENDERER_CANVAS_METRICS_H
#define NXR_UI_RENDERER_CANVAS_METRICS_H

#include "include/core/SkMatrix.h"
#include "include/core/SkSize.h"

namespace XOS::UI {

/**
 * @brief Rendering parameters in the view's own coordinate system.
 */
struct CanvasMetrics {
    /**
     * @brief Layout extent in logical pixels.
     */
    SkSize logical_size_{};

    /**
     * @brief Backing extent rounded up to whole physical pixels.
     */
    SkISize physical_size_{};

    /**
     * @brief Physical pixels per logical pixel on the local horizontal and vertical axes.
     */
    SkSize pixel_ratio_ = SkSize::Make(1, 1);

    /**
     * @brief Calculate the same geometry used to allocate the drawing layer.
     * @param logicalSize Layout extent of the view.
     * @param deviceTransform Transform from local logical coordinates to device pixels.
     * @return Geometry with an empty physical extent if the backing dimensions are invalid.
     */
    [[nodiscard]] static CanvasMetrics Resolve(
        SkSize          logicalSize,
        const SkMatrix& deviceTransform) noexcept;
};

}

#endif
