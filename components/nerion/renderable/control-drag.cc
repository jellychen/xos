/**
 * @file control-drag.cc
 * @brief Apply a reversible, pointer-owned transform from its initial local pose.
 */

#include "control-drag.h"
#include "axis.h"
#include "../scene/object-transform.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>
#ifndef GLM_ENABLE_EXPERIMENTAL
#define GLM_ENABLE_EXPERIMENTAL
#endif
#include <glm/gtx/euler_angles.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace XOS::Nerion::Detail {

/**
 * @brief Bind the topmost visible constraint and remember its initial parameter.
 * @param target Selected scene node.
 * @param point View-local logical position.
 * @param pointerId Identifier of the captured pointer.
 * @return False on a miss or singular constraint.
 */
bool ControlDrag::Begin(const Object3D& target, glm::vec2 point, std::uint64_t pointerId) {
    /*
     * Use the original contact point rather than snapping the target to the
     * mathematical centerline of a thick hit region.
     */
    start_      = point - layout_.center_;
    last_       = start_;
    pointer_id_ = pointerId;
    handle_     = layout_.handles_.Pick(start_);
    if (handle_ == ControlHandle::NONE) {
        return false;
    }

    /*
     * Store the exact authored attributes. In particular, decomposing a matrix
     * into TRS would lose a reflection or shear even if the user cancelled.
     */
    if (target.Parent()) {
        parent_id_ = target.Parent()->Id();
    }
    parent_         = target.Parent() ? WorldTransform(*target.Parent()) : glm::mat4{1};
    position_       = target.position_;
    rotation_       = target.rotation_;
    scale_          = target.scale_;
    quaternion_     = target.quaternion_;
    matrix_         = target.matrix_;
    rotation_basis_ = LocalRotation(target);

    /*
     * Translation uses a world intersection. Rotation unwraps signed local
     * angles. Scale must start at a nonzero distance to define a ratio.
     */
    if (layout_.handles_.segment_) {
        /*
         * A shaft drag is a rigid translation at the start depth. An endpoint
         * uses its own depth and can move independently of the opposite end.
         */
        const auto& axis = static_cast<const Axis&>(target);
        start_point_     = axis.start_;
        end_point_       = axis.target_;
        segment_frame_   = LocalTransform(axis);
        return true;
    }
    if (handle_ <= ControlHandle::MOVE_SCREEN || handle_ == ControlHandle::HAFT) {
        const auto op     = handle_ == ControlHandle::HAFT ? ControlHandle::MOVE_Z : handle_;
        const auto offset = layout_.Offset(op, start_);
        if (!offset) {
            return false;
        }
        offset_ = *offset;
    } else if (handle_ <= ControlHandle::ROTATE_Z) {
        const int i = int(handle_) - int(ControlHandle::ROTATE_X);
        if (layout_.handles_.EdgeOn(i)) {
            const auto& [a, b] = layout_.handles_.rings_[i];
            const auto radius  = layout_.handles_.radius_ * ControlPaths::kRotationRadius;
            const auto major   = glm::dot(a, a) > glm::dot(b, b) ? a : b;
            if (glm::dot(major, major) < 1e-12f) {
                return false;
            }
            auto direction = glm::normalize(major);
            /*
             * Inside the stroke's pick tolerance a plane inverse amplifies tiny
             * pointer jitter. Start on the visible quarter and drag along its
             * projected length, including through the pivot and past either end.
             */
            if (glm::dot(b - a, direction) < 0) {
                direction = -direction;
            }
            const auto x = glm::dot(a, direction);
            const auto y = glm::dot(b, direction);
            slide_       = direction / (radius * std::hypot(x, y));
            angle_ = std::atan2(y, x) - std::acos(std::clamp(glm::dot(start_, slide_), -1.f, 1.f));
        } else {
            const auto angle = layout_.Angle(i, start_);
            if (!angle) {
                return false;
            }
            angle_ = *angle;
        }
    } else if (handle_ == ControlHandle::SCALE_ALL) {
        return glm::length(start_) > 1e-4f;
    } else {
        const auto i = int(handle_) - int(ControlHandle::SCALE_X);
        return glm::dot(start_, layout_.handles_.axes_[i]) > 1e-4f;
    }
    return true;
}

/**
 * @brief Check whether the original parent-local constraint still makes sense.
 * @param target Currently attached node.
 * @return False after an ancestor transform or parent identity changes.
 */
bool ControlDrag::Matches(const Object3D& target) const {
    if (layout_.handles_.segment_ && LocalTransform(target) != segment_frame_) {
        return false;
    }
    const auto* parent = target.Parent();
    return parent ? parent->Id() == parent_id_ && WorldTransform(*parent) == parent_ : !parent_id_;
}

/**
 * @brief Solve a new sample relative to the original transform, avoiding incremental drift.
 * @param target Captured node in the original parent.
 * @param point New logical position.
 * @return True when the target accepted a different pointer position.
 */
bool ControlDrag::Apply(Object3D& target, glm::vec2 point) {
    /*
     * Repeated platform motion events must not generate duplicate edit records.
     */
    const auto p = point - layout_.center_;
    if (p == last_ || !std::isfinite(p.x) || !std::isfinite(p.y)) {
        return false;
    }
    if (layout_.handles_.segment_) {
        const auto pixels = p - start_;
        const auto ratio  = handle_ == ControlHandle::AXIS_TARGET && !view_->orthographic_
                                ? layout_.end_depth_ / layout_.eye_depth_
                                : 1.0f;
        const auto delta =
            layout_.to_parent_ * ((pixels.x * layout_.right_ + pixels.y * layout_.down_) * ratio);
        if (!std::isfinite(delta.x) || !std::isfinite(delta.y) || !std::isfinite(delta.z)) {
            return false;
        }

        /*
         * Derive both points from the same initial data, never from the last
         * preview. This prevents drift and preserves the direction of a line drag.
         */
        auto& axis = static_cast<Axis&>(target);
        if (handle_ != ControlHandle::AXIS_TARGET) {
            axis.start_.Set(
                start_point_.x_ + delta.x, start_point_.y_ + delta.y, start_point_.z_ + delta.z);
        }
        if (handle_ != ControlHandle::AXIS_START) {
            axis.target_.Set(
                end_point_.x_ + delta.x, end_point_.y_ + delta.y, end_point_.z_ + delta.z);
        }
    } else if (handle_ <= ControlHandle::MOVE_SCREEN || handle_ == ControlHandle::HAFT) {
        /*
         * Operate in parent space. Only the affine translation column changes
         * when the target has an imported matrix override.
         */
        const auto op     = handle_ == ControlHandle::HAFT ? ControlHandle::MOVE_Z : handle_;
        const auto offset = layout_.Offset(op, p);
        if (!offset) {
            return false;
        }
        const auto initial = matrix_ ? glm::vec3{glm::make_mat4(matrix_->data())[3]}
                                     : glm::vec3{position_.x_, position_.y_, position_.z_};
        const auto value   = initial + (*offset - offset_);
        if (!std::isfinite(value.x) || !std::isfinite(value.y) || !std::isfinite(value.z)) {
            return false;
        }
        if (matrix_) {
            target.matrix_ = matrix_;
            std::copy_n(glm::value_ptr(value), 3, target.matrix_->data() + 12);
        } else {
            target.position_.Set(value.x, value.y, value.z);
        }
    } else if (handle_ <= ControlHandle::ROTATE_Z) {
        /*
         * Unwrap adjacent samples across -pi/pi so dragging through multiple
         * revolutions never reverses direction or jumps at the branch cut.
         */
        const int i = int(handle_) - int(ControlHandle::ROTATE_X);
        if (slide_ != glm::vec2{}) {
            sweep_ = glm::dot(p - start_, slide_);
        } else {
            const auto angle = layout_.Angle(i, p);
            const auto last  = layout_.Angle(i, last_);
            if (!angle || !last) {
                return false;
            }
            sweep_ += std::remainder(double(*angle) - *last, 2 * std::numbers::pi);
        }
        const auto turn = float(std::remainder(sweep_, 2 * std::numbers::pi));
        if (matrix_) {
            /*
             * Rotate the entire linear basis about its selected column in
             * parent space. Keep the exact origin, scale lengths and shear.
             */
            auto       local = glm::make_mat4(matrix_->data());
            const auto axis  = glm::normalize(glm::vec3{local[i]});
            const auto spin  = glm::rotate(glm::mat4{1}, turn, axis);
            const auto pivot = local[3];
            local            = spin * local;
            local[3]         = pivot;
            target.matrix_   = matrix_;
            std::copy_n(glm::value_ptr(local), 16, target.matrix_->data());
        } else {
            /*
             * Post-multiply the rotation before applying the authored scale.
             * Keep Euler-controlled objects editable via their existing fields.
             */
            const auto value = glm::rotate(rotation_basis_, turn, glm::mat3{1}[i]);
            if (quaternion_) {
                const auto q       = glm::normalize(glm::quat_cast(value));
                target.quaternion_ = {q.x, q.y, q.z, q.w};
            } else {
                auto& euler = target.rotation_;
                glm::extractEulerAngleXYZ(value, euler.x_, euler.y_, euler.z_);
            }
        }
    } else {
        /*
         * Use signed motion along a single projected axis or radial distance for
         * the outer ring. Preserve negative authored scales without crossing zero.
         */
        const bool  all  = handle_ == ControlHandle::SCALE_ALL;
        const int   i    = int(handle_) - int(ControlHandle::SCALE_X);
        const auto& axes = layout_.handles_.axes_;
        const float gain = all ? glm::length(p) / glm::length(start_)
                               : glm::dot(p, axes[i]) / glm::dot(start_, axes[i]);
        if (!std::isfinite(gain)) {
            return false;
        }
        stretch_ = std::clamp(gain, 0.001f, 1000.0f);
        glm::vec3 factors{all ? stretch_ : 1.0f};
        if (!all) {
            factors[i] = stretch_;
        }
        if (matrix_) {
            const auto value = glm::scale(glm::make_mat4(matrix_->data()), factors);
            target.matrix_   = matrix_;
            std::copy_n(glm::value_ptr(value), 16, target.matrix_->data());
        } else {
            target.scale_.Set(scale_.x_ * factors.x, scale_.y_ * factors.y, scale_.z_ * factors.z);
        }
    }
    last_ = p;
    return true;
}

/**
 * @brief Restore the edited transform without converting between representations.
 * @param target Selected object.
 */
void ControlDrag::Restore(Object3D& target) const noexcept {
    /*
     * Reparenting can introduce a deliberate new local transform. Never copy an
     * old coordinate frame into a different parent on cancellation.
     */
    if (layout_.handles_.segment_) {
        auto& axis   = static_cast<Axis&>(target);
        axis.start_  = start_point_;
        axis.target_ = end_point_;
        return;
    }
    if (target.Parent() ? target.Parent()->Id() != parent_id_ : parent_id_.has_value()) {
        return;
    }
    if (matrix_) {
        target.matrix_ = matrix_;
    } else if (handle_ <= ControlHandle::MOVE_SCREEN || handle_ == ControlHandle::HAFT) {
        target.position_ = position_;
    } else if (handle_ <= ControlHandle::ROTATE_Z) {
        target.rotation_   = rotation_;
        target.quaternion_ = quaternion_;
    } else {
        target.scale_ = scale_;
    }
}

}
