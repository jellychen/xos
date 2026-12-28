/**
 * @file guide-frame.h
 * @brief Transient camera context shared by all visible editor guides.
 */

#ifndef NXR_RENDERABLE_GUIDE_FRAME_H
#define NXR_RENDERABLE_GUIDE_FRAME_H

#include "../adapter/draw.h"
#include "../scene/camera/viewport.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Borrow frame resources during guide recording. Do not retain this object.
 */
struct GuideFrame {
    /**
     * @brief Full logical camera, clip crop and cropped world-to-clip transform.
     */
    CameraViewport view_;
    const Matrix&  viewport_;
    const Matrix&  projection_;

    /**
     * @brief Physical pixels per logical unit and destination packet stream.
     */
    float              pixel_ratio_;
    std::vector<Draw>& draws_;

    /**
     * @brief Share the isolated helper attachment across every guide in this view.
     */
    bool guide_depth_{};

    /**
     * @brief Map positions relative to a logical screen pivot to native clip space.
     * @param center Logical position from the top left.
     * @return Matrix including the view crop.
     */
    [[nodiscard]] Matrix Placement(glm::vec2 center) const noexcept;

    /**
     * @brief Record a depth-tested or overlay stroke using the native wide-line pipeline.
     * @param geometry Shared segment buffer.
     * @param transform Segment-to-clip transform.
     * @param style Stroke coverage, color and depth rules.
     * @param opacity Inherited node opacity.
     */
    void Stroke(
        const std::shared_ptr<const Geometry>& geometry,
        const Matrix&                          transform,
        const LineMaterial&                    style,
        float                                  opacity) const;
};

}

#endif
