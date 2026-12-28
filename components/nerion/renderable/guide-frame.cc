/**
 * @file guide-frame.cc
 * @brief Native guide packet recording without auxiliary framebuffers.
 */

#include "guide-frame.h"

#include <cmath>

namespace XOS::Nerion::Detail {

/**
 * @brief Apply the viewport crop after the pivot-relative screen placement.
 * @param center Logical position in the full view.
 * @return Position transform with constant depth.
 */
Matrix GuideFrame::Placement(glm::vec2 center) const noexcept {
    Matrix transform{1};
    transform[0][0] = 2.0f / view_.size_.x_;
    transform[1][1] = -2.0f / view_.size_.y_;
    transform[3]    = {transform[0][0] * center.x - 1, transform[1][1] * center.y + 1, 0.5f, 1};
    return viewport_ * transform;
}

/**
 * @brief Record a transparent stroke batch with its guide depth policy.
 * @param geometry Immutable segment source shared between the visible and hidden passes.
 * @param transform Native clip transform.
 * @param style Line shader parameters.
 * @param opacity Inherited opacity.
 */
void GuideFrame::Stroke(
    const std::shared_ptr<const Geometry>& geometry,
    const Matrix&                          transform,
    const LineMaterial&                    style,
    float                                  opacity) const {
    /*
     * Never submit empty instance ranges or invalid screen widths.
     */
    if (!geometry || !(style.width_ > 0 && std::isfinite(style.width_) && opacity > 0)) {
        return;
    }
    MeshMaterial material{style.color_, nullptr};
    material.fog_         = false;
    material.depth_test_  = style.depth_test_;
    material.depth_func_  = style.depth_func_;
    material.opacity_     = opacity;
    material.transparent_ = true;
    draws_.push_back(Draw{
        .geometry_  = geometry,
        .material_  = DrawMaterial{std::move(material), style.CopyRenderState(), {}},
        .transform_ = transform,
        .model_     = Matrix{1},
        .range_     = geometry->GetDrawRange()
    });
}

}
