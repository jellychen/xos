/**
 * @file view-projection.h
 * @brief Track the projection inputs shared by the camera and the retained viewport layers.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_DASHBOARD_VIEW_PROJECTION_H
#define APP_SR3D_COMPONENTS_MODULE_DASHBOARD_VIEW_PROJECTION_H

#include "app/sr3d/model/camera-lens.h"
#include "include/core/SkRect.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief UI-thread camera setup. Orbit angles and the pan target only affect the pose.
 */
struct ViewProjection {
    /**
     * @brief Fitted sensor rectangle, lens and normalized zoom.
     */
    SkRect     area_ = SkRect::MakeEmpty();
    CameraLens lens_;
    float      radius_ = 0;

    /**
     * @brief World scale and the fitted depth used for orthographic clipping.
     */
    float fit_   = 0;
    float depth_ = 0;

    /**
     * @brief Effective projection, mesh layer visibility and helper composition.
     */
    bool perspective_ = false;
    bool hidden_      = false;
    bool split_       = false;
    float perspective_weight_ = 1.f;

    /**
     * @brief Rebuild the camera on any projection change, including subpixel resizes.
     * @param other New viewport setup for this dashboard.
     * @return True when the existing projection and layer bindings remain valid.
     */
    bool operator==(const ViewProjection& other) const = default;
};

}

#endif
