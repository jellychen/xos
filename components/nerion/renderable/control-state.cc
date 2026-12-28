/**
 * @file control-state.cc
 * @brief Use one projected frame for semantic ray hits and native GPU draws.
 */

#include "control-state.h"
#include "guide-frame.h"
#include "axis.h"
#include "haft.h"
#include "../scene/material/basic.h"

#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Test inherited visibility without requiring the last rendered frame.
 * @param node Control or target in the scene hierarchy.
 * @return False if any parent hides this subtree.
 */
[[nodiscard]] bool Visible(const Object3D& node) noexcept {
    /*
     * Ancestor layers filter only their own primitives, unlike visibility and opacity.
     */
    for (auto* item = &node; item; item = item->Parent()) {
        if (!item->visible_ || !(item->Opacity() > 0)) {
            return false;
        }
    }
    return true;
}

}

/**
 * @brief Resolve the current pivot and handle state for one independent camera.
 * @param control Control that owns the selection.
 * @param view Camera snapshot including its layer filter.
 * @param layout Output projection for input or drawing.
 * @return True for an active, nondegenerate selection.
 */
bool ControlState::Resolve(
    const EditorControl&  control,
    const CameraViewport& view,
    ControlLayout&        layout) const {
    const auto  selected = target_.lock();
    const auto* target   = external_ ? selected.get() : &control;
    if (!enabled_ || !target || !Visible(control) || !control.layers_.Test(view.layers_) ||
        (external_ &&
         (target == &control || !Visible(*target) || !target->layers_.Test(view.layers_)))) {
        return false;
    }

    if (!layout.Project(*target, view, external_ ? nullptr : dynamic_cast<const Axis*>(&control))) {
        return false;
    }
    const auto* haft = external_ ? nullptr : dynamic_cast<const Haft*>(&control);
    layout.handles_.haft_ = haft != nullptr;
    layout.handles_.guide_ = haft && haft->guide_;
    layout.handles_.centered_ = haft && haft->centered_;
    layout.handles_.depth_drag_ = haft && haft->depth_drag_;
    if (layout.handles_.depth_drag_) {
        // The Y rotation ring starts on Z, before short translation axes are hidden.
        const auto z = layout.handles_.rings_[1][0];
        layout.handles_.axes_[2] = z;
        // Freeze a screen-space gain at capture. A head-on shaft has no
        // well-conditioned inverse projection, but its world axis stays valid.
        const float extent = glm::length(z);
        const auto direction = extent < .12f ? glm::vec2{0, -1} : z / extent;
        layout.slopes_[2] = direction / glm::length(layout.down_);
        layout.depth_[2] = 0.f;
    }

    /*
     * A turn is measured in the original local frame. Anchor its arc there until
     * release so the live rotation cannot move the reference under the pointer.
     */
    auto& handles      = layout.handles_;
    handles.mode_      = mode_;
    handles.radius_    = radius_;
    handles.clearance_ = clearance_;
    handles.highlight_ = hover_;
    if (drag_) {
        handles.active_      = drag_->handle_;
        handles.start_angle_ = drag_->angle_;
        handles.sweep_       = float(drag_->sweep_);
        handles.stretch_     = drag_->stretch_;
        if (drag_->handle_ >= ControlHandle::ROTATE_X &&
            drag_->handle_ <= ControlHandle::ROTATE_Z) {
            handles.axes_  = drag_->layout_.handles_.axes_;
            handles.rings_ = drag_->layout_.handles_.rings_;
        }
    }
    return true;
}

/**
 * @brief Find a semantic handle on the plane perpendicular to the camera at the pivot.
 * @param control Candidate scene control.
 * @param view Camera snapshot, including the receiving logical view dimensions.
 * @param ray World-space ray, independent of the camera origin.
 * @return One hit or no value for a parallel, behind-origin or missed ray.
 */
std::optional<RayIntersection>
ControlState::Intersect(const EditorControl& control, const CameraViewport& view, const Ray& ray) {
    ControlLayout layout;
    if (!control.state_->Resolve(control, view, layout)) {
        return std::nullopt;
    }

    /*
     * Retain double precision for a ray reaching a small target from a distant eye.
     * This also works for orthographic cameras and manually supplied pointer rays.
     */
    const auto       origin    = ray.Origin();
    const auto       direction = ray.Direction();
    const glm::dvec3 start{origin.x_, origin.y_, origin.z_};
    const glm::dvec3 delta{direction.x_, direction.y_, direction.z_};
    const glm::dvec3 normal{layout.forward_};
    const glm::dvec3 pivot{layout.pivot_};
    const double     facing = glm::dot(delta, normal);
    if (std::abs(facing) < 1e-9) {
        return std::nullopt;
    }
    const double distance = glm::dot(pivot - start, normal) / facing;
    if (!(distance >= 0 && std::isfinite(distance))) {
        return std::nullopt;
    }

    /*
     * Divide by the squared basis lengths because a column spans one logical
     * pixel, not one world unit. Clip only the hit, not the pivot.
     */
    const auto       relative = (start - pivot) + distance * delta;
    const glm::dvec3 right{layout.right_};
    const glm::dvec3 down{layout.down_};
    const glm::vec2  point{
        glm::dot(relative, right) / glm::dot(right, right),
        glm::dot(relative, down) / glm::dot(down, down)};
    const auto pixel = point + layout.center_;
    if (pixel.x < 0 || pixel.x >= view.size_.x_ || pixel.y < 0 || pixel.y >= view.size_.y_) {
        return std::nullopt;
    }
    const auto handle = layout.handles_.Pick(point);
    if (handle == ControlHandle::NONE) {
        return std::nullopt;
    }
    /*
     * An axis connects points at two different depths. Screen interpolation
     * requires reciprocal depth under perspective and linear depth under ortho.
     * Attribute an endpoint's full hit disk to that endpoint's own plane.
     */
    double hitDistance = distance;
    if (layout.handles_.segment_) {
        const auto tip      = layout.handles_.tip_;
        double     fraction = handle == ControlHandle::AXIS_TARGET ? 1 : 0;
        if (handle == ControlHandle::AXIS_LINE && glm::dot(tip, tip) > 0) {
            fraction = std::clamp(glm::dot(point, tip) / glm::dot(tip, tip), 0.0f, 1.0f);
        }
        const double a = layout.eye_depth_;
        const double b = layout.end_depth_;
        const double depth =
            view.orthographic_ ? std::lerp(a, b, fraction) : 1 / std::lerp(1 / a, 1 / b, fraction);
        hitDistance += (depth - a) / facing;
    }
    if (!(hitDistance >= 0 && std::isfinite(hitDistance))) {
        return std::nullopt;
    }
    return RayIntersection{
        .distance_       = hitDistance,
        .point_          = ray.At(hitDistance),
        .object_         = &control,
        .control_handle_ = handle};
}

/**
 * @brief Append a single unlit vertex-colored overlay with no private render target.
 * @param control Visible manipulator.
 * @param frame Current camera and destination packets.
 * @param opacity Effective opacity from scene traversal.
 */
void ControlState::Append(const EditorControl& control, const GuideFrame& frame, float opacity) {
    auto&         state = *control.state_;
    ControlLayout layout;
    if (!state.Resolve(control, frame.view_, layout)) {
        return;
    }

    /*
     * Translate a pivot-relative mesh into the logical view before applying its
     * crop. The device's common clip conversion handles Metal, GLES, Vulkan and D3D12.
     */
    auto& handles        = layout.handles_;
    handles.pixel_ratio_ = frame.pixel_ratio_;
    auto transform       = frame.Placement(layout.center_);
    /*
     * Billboard handles live on the same pivot plane used by Intersect.
     * A directed segment interpolates the projected depths of its clipped
     * endpoints. Keep absolute camera depth out of the geometry cache.
     */
    transform[2][2] = 0;
    if (frame.guide_depth_) {
        const auto depth = [&](glm::vec3 position) {
            const auto clip = frame.projection_ * glm::vec4{position, 1};
            return std::clamp(clip.z / clip.w, 0.f, 1.f);
        };
        transform[3][2] = depth(layout.pivot_);
        if (handles.segment_) {
            const auto end =
                layout.pivot_ + layout.forward_ * (layout.end_depth_ - layout.eye_depth_);
            transform[2][2] = depth(end) - transform[3][2];
        }
    }

    /*
     * A translation or dolly changes only the clip matrix. Keep immutable geometry
     * alive in submitted frames and replace only this control's most recent entry.
     */
    const std::lock_guard lock{state.mutex_};
    if (!state.geometry_ || !(state.cached_ == handles)) {
        state.geometry_ = handles.Build();
        state.cached_   = handles;
    }
    if (!state.geometry_) {
        return;
    }

    /*
     * All faces use the same unlit pipeline. Transparent edge vertices supply
     * coverage even without MSAA. An overlay never reads or writes model depth.
     */
    if (state.opacity_ != opacity || state.guide_depth_ != frame.guide_depth_) {
        MeshBasicMaterial material;
        material.opacity_              = opacity;
        material.transparent_          = true;
        material.fog_                  = false;
        material.depth_test_           = frame.guide_depth_;
        material.depth_write_override_ = frame.guide_depth_;
        material.force_single_pass_    = true;
        material.side_                 = MaterialSide::DOUBLE;
        state.material_                = DrawMaterial{material};
        state.opacity_                 = opacity;
        state.guide_depth_             = frame.guide_depth_;
    }
    frame.draws_.push_back(Draw{
        .geometry_  = state.geometry_,
        .material_  = state.material_,
        .transform_ = transform,
        .model_     = Matrix{1}});
}

}
