/**
 * @file control-layout.cc
 * @brief Project the pivot once and solve inverse constraints in the same frame.
 */

#include "control-layout.h"
#include "../scene/camera/axes.h"
#include "../scene/object-transform.h"

#include <glm/geometric.hpp>
#include <glm/matrix.hpp>

#include <algorithm>
#include <cmath>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Evaluate the signed area used by the two-dimensional inverse.
 * @param a First column.
 * @param b Second column.
 * @return Oriented parallelogram area.
 */
[[nodiscard]] float Cross(glm::vec2 a, glm::vec2 b) noexcept {
    return a.x * b.y - a.y * b.x;
}

}

/**
 * @brief Resolve a constant logical size and an independent world displacement per pixel.
 * @param target Node whose local axes are being edited.
 * @param view Camera state captured for this view.
 * @param segment Optional two-ended control in the target node's local space.
 * @return True for a finite, visible pivot and an invertible parent basis.
 */
bool ControlLayout::Project(
    const Object3D&       target,
    const CameraViewport& view,
    const Axis*           segment) {
    /*
     * A collapsed parent has no unique world-to-local translation. Test normalized
     * columns so a very small but well-conditioned unit conversion stays editable.
     */
    const auto parent = segment           ? WorldTransform(target)
                        : target.Parent() ? WorldTransform(*target.Parent())
                                          : glm::mat4{1};
    const auto local  = LocalTransform(target);
    const auto basis  = target.matrix_ ? glm::mat3{local} : glm::mat3{LocalRotation(target)};
    const auto normal = glm::mat3{
        glm::normalize(glm::vec3{parent[0]}),
        glm::normalize(glm::vec3{parent[1]}),
        glm::normalize(glm::vec3{parent[2]})};
    if (!(std::abs(glm::determinant(normal)) > 1e-6f)) {
        return false;
    }
    to_parent_ = glm::mat3{glm::inverse(glm::dmat3{parent})};
    /*
     * Resolve the full camera frame once for both endpoints. Clip a directed
     * segment in eye space before any perspective divide. A partially visible
     * shaft must not disappear or acquire a false handle on the near plane.
     */
    const auto& eye                       = view.pose_.eye_;
    const auto  origin                    = glm::vec3{eye.x_, eye.y_, eye.z_};
    const auto  camera                    = CameraAxes(view.pose_);
    const auto  toEye                     = glm::transpose(camera);
    const auto [left, right, bottom, top] = view.bounds_;
    glm::vec3 p;
    glm::vec3 end{};
    if (segment) {
        const auto project = [&](Vec3 point) {
            const auto world = parent * glm::vec4{point.x_, point.y_, point.z_, 1};
            return toEye * (glm::vec3{world} - origin);
        };
        p   = project(segment->GetStart());
        end = project(segment->GetTarget());
        if (std::max(p.z, end.z) < view.near_ || std::min(p.z, end.z) > view.far_) {
            return false;
        }

        /*
         * Clamp along the original segment, including an edge spanning both
         * planes. A constant-depth segment already passed the interval test.
         */
        const auto first = p;
        const auto last  = end;
        const auto clip  = [&](glm::vec3& point) {
            const float depth = std::clamp(point.z, view.near_, view.far_);
            if (point.z == depth) {
                return true;
            }
            point   = glm::mix(first, last, (depth - first.z) / (last.z - first.z));
            point.z = depth;
            return false;
        };
        handles_.segment_       = true;
        handles_.start_visible_ = clip(p);
        handles_.end_visible_   = clip(end);
        pivot_                  = origin + camera * p;
    } else {
        pivot_ = glm::vec3{parent * local[3]};
        p      = toEye * (pivot_ - origin);
    }
    if (!(p.z >= view.near_ && p.z <= view.far_ && right > left && top > bottom &&
          view.size_.x_ > 0 && view.size_.y_ > 0 && (view.orthographic_ || p.z > 0))) {
        return false;
    }

    /*
     * Orthographic bounds are already in world units. Perspective pixels expand
     * linearly with depth. A negative vertical scale puts the input origin at top left.
     */
    const glm::vec2 pixels{view.size_.x_ / (right - left), view.size_.y_ / (bottom - top)};
    const float     ratio = view.orthographic_ ? 1.0f : view.near_ / p.z;
    const auto      scale = ratio * pixels;
    /*
     * Divide by the frustum span before multiplying by the viewport. A centered
     * pivot then maps to exactly half the logical size at every zoom level.
     */
    center_ = {
        (p.x * ratio - left) / (right - left) * view.size_.x_,
        (p.y * ratio - top) / (bottom - top) * view.size_.y_};
    eye_depth_ = end_depth_ = p.z;
    forward_                = camera[2];
    right_                  = camera[0] / scale.x;
    down_                   = camera[1] / scale.y;
    if (!std::isfinite(center_.x) || !std::isfinite(center_.y)) {
        return false;
    }

    /*
     * A directed segment uses actual 3D positions instead of scaled local axes.
     */
    if (segment) {
        /*
         * Each endpoint has its own pixel density. Project the actual 3D
         * midpoint to avoid sliding the arrowhead as the camera orbits.
         */
        end_depth_           = end.z;
        const auto endRatio  = view.orthographic_ ? 1.0f : view.near_ / end.z;
        const auto tip       = (glm::vec2{end} * endRatio - glm::vec2{left, top}) * pixels;
        handles_.tip_        = tip - center_;
        const float fraction = view.orthographic_ ? 0.5f : end.z / (p.z + end.z);
        handles_.midpoint_   = handles_.tip_ * fraction;
        return std::isfinite(tip.x) && std::isfinite(tip.y);
    }

    /*
     * Preserve foreshortening along the actual eye ray. Keep the handle size
     * independent of distance, object scale and field of view.
     */
    std::array<glm::vec2, 3> projected{};
    const auto sight = view.orthographic_ ? forward_ : glm::normalize(pivot_ - origin);
    for (int i = 0; i < 3; ++i) {
        const auto axis   = glm::mat3{parent} * basis[i];
        const auto length = glm::length(axis);
        if (!(length > 0 && std::isfinite(length))) {
            return false;
        }
        axes_[i] = axis / length;

        /*
         * The denominator 1 + depth * distance accounts for perspective while
         * dragging along a receding axis rather than using a fixed pixel gain.
         */
        const auto v      = glm::transpose(camera) * axes_[i];
        depth_[i]         = view.orthographic_ ? 0.0f : v.z / p.z;
        slopes_[i]        = (glm::vec2{v} - glm::vec2{p} * depth_[i]) * scale;
        const auto extent = glm::length(glm::cross(axes_[i], sight));
        const auto slope  = glm::length(slopes_[i]);
        projected[i] =
            slope > 0 && std::isfinite(slope) ? (slopes_[i] / slope) * extent : glm::vec2{0};
        handles_.axes_[i] = extent > 0.09f ? projected[i] : glm::vec2{0};
    }

    /*
     * Rotation arcs still have visible length when a shaft points at the eye.
     * Keep their true endpoints independent of translation and scale filtering.
     */
    for (int i = 0; i < 3; ++i) {
        handles_.rings_[i] = {projected[(i + 1) % 3], projected[(i + 2) % 3]};
    }
    return true;
}

/**
 * @brief Invert the projected axis or plane at the actual pointer location.
 * @param handle Selected translation operation.
 * @param point Pointer displacement from the fixed pivot.
 * @return Parent-local displacement, excluding the initial grab offset.
 */
std::optional<glm::vec3> ControlLayout::Offset(ControlHandle handle, glm::vec2 point) const {
    /*
     * The screen handle moves parallel to the film without changing camera depth.
     */
    if (handle == ControlHandle::MOVE_SCREEN) {
        return to_parent_ * (right_ * point.x + down_ * point.y);
    }

    /*
     * Project orthogonally onto the visible shaft, then undo perspective along it.
     * Reject the vanishing point and its far side instead of flipping the object.
     */
    if (handle <= ControlHandle::MOVE_Z) {
        const int  i     = int(handle) - int(ControlHandle::MOVE_X);
        const auto slope = slopes_[i];
        const auto t     = glm::dot(point, slope) / glm::dot(slope, slope);
        const auto w     = 1.0f - depth_[i] * t;
        if (!(w > 1e-5f)) {
            return std::nullopt;
        }
        return to_parent_ * (axes_[i] * (t / w));
    }

    /*
     * Solve the two projected basis columns with Cramer's rule. This remains
     * valid when a rotated nonuniform parent makes the axes nonorthogonal.
     */
    const int  normal = int(handle) - int(ControlHandle::MOVE_YZ);
    const int  i      = (normal + 1) % 3;
    const int  j      = (normal + 2) % 3;
    const auto a      = slopes_[i] - point * depth_[i];
    const auto b      = slopes_[j] - point * depth_[j];
    const auto det    = Cross(a, b);
    if (!(std::abs(det) > 1e-6f * glm::length(a) * glm::length(b))) {
        return std::nullopt;
    }

    /*
     * A ray crossing the horizon may intersect the infinite plane behind the eye.
     */
    const auto u = Cross(point, b) / det;
    const auto v = Cross(a, point) / det;
    if (!(1.0f + u * depth_[i] + v * depth_[j] > 1e-5f)) {
        return std::nullopt;
    }
    return to_parent_ * (axes_[i] * u + axes_[j] * v);
}

/**
 * @brief Measure angle in the unprojected rotation plane.
 * @param axis Index of the selected local axis.
 * @param point Logical pointer relative to the initial pivot.
 * @return Local angle, excluding the unstable center of the ellipse.
 */
std::optional<float> ControlLayout::Angle(int axis, glm::vec2 point) const {
    /*
     * A point at the pivot has no direction. Keep the last valid sample until
     * the pointer leaves this small dead zone.
     */
    const auto& [a, b] = handles_.rings_[axis];
    const auto det     = Cross(a, b);
    if (glm::dot(point, point) < 4 || std::abs(det) < 1e-5f) {
        return std::nullopt;
    }
    return std::atan2(Cross(a, point) / det, Cross(point, b) / det);
}

}
