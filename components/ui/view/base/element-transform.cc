/**
 * @file element-transform.cc
 * @brief Composes visual transforms without modifying the Yoga layout tree.
 */

#include "element.h"

#include "element-host.h"
#include "element-transform.h"

#include <cmath>

namespace XOS::UI {
namespace {

/**
 * @brief Check the finite coordinate units allowed for a transform pivot.
 * @param coordinate Candidate logical length or percentage.
 * @return True for a finite point or percentage value.
 */
bool IsValidOrigin(YGValue coordinate) noexcept {
    return (coordinate.unit == YGUnitPoint || coordinate.unit == YGUnitPercent) &&
           std::isfinite(coordinate.value);
}

/**
 * @brief Resolve one origin axis using its post-layout size.
 * @param coordinate Configured logical origin length.
 * @param extent Logical element size on the axis.
 * @return Origin in element-local logical pixels.
 */
float ResolveOrigin(YGValue coordinate, float extent) noexcept {
    return coordinate.unit == YGUnitPercent ? (coordinate.value / 100.f) * extent
                                            : coordinate.value;
}

}

/**
 * @brief Replace a finite affine matrix and retire its old and new parent damage.
 * @param matrix Element-local transform.
 * @return True for a valid two-dimensional matrix.
 */
bool Element::SetTransform(const SkMatrix& matrix) {
    if (!matrix.isFinite() || matrix.hasPerspective()) {
        return false;
    }
    if (GetBaseTransform() != matrix) {
        const auto previous = GetTransform();
        if (!transform_) {
            transform_ = std::make_unique<Detail::ElementTransform>();
        }
        transform_->matrix_ = matrix;
        InvalidateTransformChange(previous);
    }
    return true;
}

/**
 * @brief Return the current visual matrix independently of layout and the pivot.
 * @return Element-local matrix or the identity.
 */
SkMatrix Element::GetTransform() const noexcept {
    return GetVisualTransform(GetStates());
}

/**
 * @brief Read the underlying transform for direct assignments and built-in tracks.
 * @return Borrowed base matrix or identity when no transform has been assigned.
 */
const SkMatrix& Element::GetBaseTransform() const noexcept {
    return transform_ ? transform_->matrix_ : SkMatrix::I();
}

/**
 * @brief Choose the last animation sample, an interaction override or the base matrix.
 * @param state Interaction state to use when no transform is being interpolated.
 * @return Borrowed matrix in the element's local coordinate system.
 */
const SkMatrix& Element::GetVisualTransform(ElementStates state) const noexcept {
    if (state_styles_) {
        if (const auto* sample = GetStateTransitionSample(); sample && sample->transform_) {
            return *sample->transform_;
        }
        if (const auto& matrix = GetStateValue(&ElementStateStyle::transform_, state)) {
            return *matrix;
        }
    }
    return GetBaseTransform();
}

/**
 * @brief Update the configured pivot without invalidating intrinsic layout.
 * @param x Horizontal logical point or percentage.
 * @param y Vertical logical point or percentage.
 * @return True when both lengths are valid.
 */
bool Element::SetTransformOrigin(YGValue x, YGValue y) {
    if (!IsValidOrigin(x) || !IsValidOrigin(y)) {
        return false;
    }
    const auto previous = GetTransformedBounds();
    if (!transform_) {
        transform_ = std::make_unique<Detail::ElementTransform>();
    }
    if (transform_->origin_x_ != x || transform_->origin_y_ != y) {
        transform_->origin_x_ = x;
        transform_->origin_y_ = y;
        if (HasTransform()) {
            InvalidateTransform(previous);
        }
    }
    return true;
}

/**
 * @brief Identify elements that need affine rendering and inverse hit testing.
 * @return True when the matrix changes element-local positions.
 */
bool Element::HasTransform() const noexcept {
    return (transform_ || state_styles_) && !GetVisualTransform(GetStates()).isIdentity();
}

/**
 * @brief Map local points through the configured pivot and parent translation.
 * @param offset Extra translation supplied by the parent.
 * @return Matrix from element-local to parent-local coordinates.
 */
SkMatrix Element::GetParentTransform(SkPoint offset) const noexcept {
    return GetParentTransform(GetVisualTransform(GetStates()), offset);
}

/**
 * @brief Apply Yoga translation and the transform origin to an explicit visual matrix.
 * @param visual Element-local matrix before applying the origin.
 * @param offset Extra translation supplied by the parent.
 * @return Matrix from element-local to parent-local coordinates.
 */
SkMatrix Element::GetParentTransform(const SkMatrix& visual, SkPoint offset) const noexcept {
    const auto x = bounds_.x() + offset.x();
    const auto y = bounds_.y() + offset.y();
    if (visual.isIdentity()) {
        return SkMatrix::Translate(x, y);
    }
    const auto originX =
        transform_ ? ResolveOrigin(transform_->origin_x_, bounds_.width()) : bounds_.width() * .5f;
    const auto originY = transform_ ? ResolveOrigin(transform_->origin_y_, bounds_.height())
                                    : bounds_.height() * .5f;
    auto       matrix  = visual;
    matrix.preTranslate(-originX, -originY);
    matrix.postTranslate(x + originX, y + originY);
    return matrix;
}

/**
 * @brief Return the element's transformed extent for culling or damage.
 * @param offset Extra translation supplied by the parent.
 * @return Conservative axis-aligned parent-local rectangle.
 */
SkRect Element::GetTransformedBounds(SkPoint offset) const noexcept {
    if (!transform_ && !state_styles_) {
        return bounds_.makeOffset(offset);
    }
    const auto& matrix = GetVisualTransform(GetStates());
    return matrix.isIdentity() ? bounds_.makeOffset(offset)
                               : GetParentTransform(matrix, offset)
                                     .mapRect(SkRect::MakeWH(bounds_.width(), bounds_.height()));
}

/**
 * @brief Invalidate transformed positions only when the displayed matrix changes.
 * @param previous Effective affine matrix before the change.
 */
void Element::InvalidateTransformChange(const SkMatrix& previous) noexcept {
    if (previous != GetVisualTransform(GetStates())) {
        const auto previousBounds =
            previous.isIdentity() ? bounds_
                                  : GetParentTransform(previous, {})
                                        .mapRect(SkRect::MakeWH(bounds_.width(), bounds_.height()));
        InvalidateTransform(previousBounds);
    }
}

/**
 * @brief Invalidate parent placement while preserving unchanged local raster content.
 * @param oldBounds Previous parent-local box before scrolling offsets.
 */
void Element::InvalidateTransform(const SkRect& oldBounds) noexcept {
    if (parent_) {
        InvalidateParentSpatialIndex();
        const auto shift  = parent_->GetChildOffset(*this);
        auto       damage = GetTransformedBounds(shift);
        damage.join(oldBounds.makeOffset(shift));
        if (decoration_ || !damage.isFinite()) {
            parent_->InvalidateAppearance();
        } else {
            parent_->InvalidatePaint(damage);
        }
    } else if (host_) {
        host_->Invalidate();
    }
}

}
