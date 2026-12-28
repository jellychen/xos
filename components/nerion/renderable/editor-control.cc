/**
 * @file editor-control.cc
 * @brief Selection, pointer capture and reversible editor transactions.
 */

#include "editor-control.h"
#include "control-state.h"
#include "guide-frame.h"

#include <cmath>
#include <stdexcept>
#include <utility>

namespace XOS::Nerion {
namespace {

/**
 * @brief Reject new captures outside the active view. Existing captures may leave it.
 * @param viewport Logical extent.
 * @param point Pointer relative to the view origin.
 * @return True for a point in the half-open view rectangle.
 */
[[nodiscard]] bool ContainsPoint(PixelSize viewport, Vec2 point) noexcept {
    return point.x_ >= 0 && point.x_ < viewport.width_ && point.y_ >= 0 &&
           point.y_ < viewport.height_;
}

/**
 * @brief Resolve camera bounds in logical units, independent of backing scale.
 * @param camera Active camera.
 * @param viewport Positive logical extent.
 * @return Snapshot used for picking or validating a drag.
 */
[[nodiscard]] Detail::CameraViewport Capture(const Camera& camera, PixelSize viewport) {
    return {
        camera,
        float(viewport.width_) / viewport.height_,
        {float(viewport.width_), float(viewport.height_)}
    };
}

/**
 * @brief Detect camera changes that invalidate the frozen drag plane.
 * @param first Projection at pointer down.
 * @param next Projection at this event.
 * @return True while pixel positions have the same world-space interpretation.
 */
[[nodiscard]] bool SameView(
    const Detail::CameraViewport& first,
    const Detail::CameraViewport& next) noexcept {
    const auto equal = [](Vec3 a, Vec3 b) { return a.x_ == b.x_ && a.y_ == b.y_ && a.z_ == b.z_; };
    return equal(first.pose_.eye_, next.pose_.eye_) &&
           equal(first.pose_.forward_, next.pose_.forward_) &&
           equal(first.pose_.up_, next.pose_.up_) && first.size_.x_ == next.size_.x_ &&
           first.size_.y_ == next.size_.y_ && first.bounds_ == next.bounds_ &&
           first.orthographic_ == next.orthographic_ && first.near_ == next.near_ &&
           first.far_ == next.far_;
}

}

/**
 * @brief Initialize one internal handle state or a weakly selected object editor.
 * @param size Default logical size.
 * @param external True for editing another scene object.
 */
EditorControl::EditorControl(float size, bool external)
    : state_(std::make_unique<Detail::ControlState>()) {
    state_->radius_   = size;
    state_->external_ = external;
}

/**
 * @brief Publish a single native overlay draw for this projection.
 * @param frame Borrowed projection and destination.
 * @param opacity Effective opacity.
 */
void EditorControl::Record(const Detail::GuideFrame& frame, float opacity) const {
    Detail::ControlState::Append(*this, frame, opacity);
}

/**
 * @brief Release a captured edit without leaving a partial preview in the scene.
 */
EditorControl::~EditorControl() {
    if (state_->drag_) {
        if (const auto target = state_->target_.lock()) {
            state_->drag_->Restore(*target);
        }
    }
}

/**
 * @brief Suspend picking and rendering together.
 * @param enabled True to resume operation on the current target.
 * @return This control.
 */
EditorControl& EditorControl::SetEnabled(bool enabled) {
    if (!enabled) {
        Cancel();
        state_->hover_ = Handle::NONE;
    }
    state_->enabled_ = enabled;
    return *this;
}

/**
 * @brief Configure the logical size, leaving the selected object's scale untouched.
 * @param pixels Positive finite ring radius.
 * @return This control.
 * @throws std::invalid_argument For a nonpositive or nonfinite radius.
 */
EditorControl& EditorControl::SetSize(float pixels) {
    if (!(pixels > 0 && std::isfinite(pixels))) {
        throw std::invalid_argument("Control size must be finite and positive");
    }
    if (pixels != state_->radius_) {
        Cancel();
        state_->hover_  = Handle::NONE;
        state_->radius_ = pixels;
    }
    return *this;
}

/**
 * @brief Test the same projected paths as a scene ray, without allocating a hit list.
 * @param camera Camera of the receiving view.
 * @param viewport Logical view dimensions.
 * @param point Logical pointer position.
 * @return Frontmost operation or NONE.
 */
EditorControl::Handle EditorControl::Pick(const Camera& camera, PixelSize viewport, Vec2 point)
    const {
    if (!ContainsPoint(viewport, point)) {
        return Handle::NONE;
    }

    /*
     * Do not depend on the last rendered frame. Two views may show one selection
     * through different camera projections or at different pixel ratios.
     */
    Detail::ControlLayout layout;
    if (!state_->Resolve(*this, Capture(camera, viewport), layout)) {
        return Handle::NONE;
    }
    return layout.handles_.Pick(glm::vec2{point.x_, point.y_} - layout.center_);
}

/**
 * @brief Claim one pointer only after a successful handle pick.
 * @param camera Camera displaying this selection.
 * @param viewport Logical view dimensions.
 * @param point Pointer position in logical pixels.
 * @param pointerId Unique identifier for the drag.
 * @return True if the host should forward subsequent events to this control.
 */
bool EditorControl::PointerDown(
    const Camera& camera,
    PixelSize     viewport,
    Vec2          point,
    std::uint64_t pointerId) {
    if (state_->drag_ || !ContainsPoint(viewport, point)) {
        return false;
    }

    /*
     * Publish capture only after both the projection and the grab offset are valid.
     */
    Detail::ControlDrag drag;
    drag.view_           = Capture(camera, viewport);
    const auto  selected = state_->target_.lock();
    auto* const target   = state_->external_ ? selected.get() : this;
    if (!target || !state_->Resolve(*this, *drag.view_, drag.layout_) ||
        !drag.Begin(*target, {point.x_, point.y_}, pointerId)) {
        return false;
    }
    state_->drag_  = drag;
    state_->hover_ = drag.handle_;
    if (on_change_) {
        on_change_(Stage::BEGIN, drag.handle_);
    }
    return state_->drag_.has_value();
}

/**
 * @brief Track hover while idle or update the captured object's original constraint.
 * @param camera Current camera.
 * @param viewport Logical view dimensions.
 * @param point Pointer position, which can leave the view during capture.
 * @param pointerId Event source.
 * @return True when the visible state changed.
 */
bool EditorControl::PointerMove(
    const Camera& camera,
    PixelSize     viewport,
    Vec2          point,
    std::uint64_t pointerId) {
    auto& drag = state_->drag_;
    if (!drag) {
        const auto next = Pick(camera, viewport, point);
        return std::exchange(state_->hover_, next) != next;
    }

    /*
     * A second finger cannot take over a gesture or cancel the original pointer.
     * A changed camera or parent cannot interpret the original constraint safely.
     */
    if (drag->pointer_id_ != pointerId) {
        return false;
    }
    const auto  selected = state_->target_.lock();
    auto* const target   = state_->external_ ? selected.get() : this;
    if (!target || !drag->Matches(*target) || viewport.width_ <= 0 || viewport.height_ <= 0 ||
        !SameView(*drag->view_, Capture(camera, viewport)) || !visible_ || !target->visible_) {
        return Cancel();
    }
    if (!drag->Apply(*target, {point.x_, point.y_})) {
        return false;
    }
    if (on_change_) {
        on_change_(Stage::CHANGE, drag->handle_);
    }
    return true;
}

/**
 * @brief Commit only the captured pointer's transaction.
 * @param pointerId Event source.
 * @return True when capture was released.
 */
bool EditorControl::PointerUp(std::uint64_t pointerId) {
    if (!state_->drag_ || state_->drag_->pointer_id_ != pointerId) {
        return false;
    }
    const auto  selected = state_->target_.lock();
    auto* const target   = state_->external_ ? selected.get() : this;
    if (!target || !state_->drag_->Matches(*target)) {
        return Cancel();
    }

    /*
     * Release before notification so the host may immediately change selections.
     */
    const auto handle = Active();
    state_->drag_.reset();
    state_->hover_ = Handle::NONE;
    if (on_change_) {
        on_change_(Stage::END, handle);
    }
    return true;
}

/**
 * @brief Restore the pre-drag property and drop pointer ownership.
 * @return False if no transaction was active.
 */
bool EditorControl::Cancel() {
    if (!state_->drag_) {
        return false;
    }
    const auto handle   = Active();
    const auto selected = state_->target_.lock();
    if (auto* target = state_->external_ ? selected.get() : this) {
        state_->drag_->Restore(*target);
    }
    state_->drag_.reset();
    state_->hover_ = Handle::NONE;
    if (on_change_) {
        on_change_(Stage::CANCEL, handle);
    }
    return true;
}

/**
 * @brief Return the operation locked to the captured pointer.
 * @return NONE when no gesture is active.
 */
EditorControl::Handle EditorControl::Active() const noexcept {
    return state_->drag_ ? state_->drag_->handle_ : Handle::NONE;
}

/**
 * @brief Read the current highlight.
 * @return Hovered handle, or NONE after the weak selection expires.
 */
EditorControl::Handle EditorControl::Hovered() const noexcept {
    return state_->external_ && state_->target_.expired() ? Handle::NONE : state_->hover_;
}

}
