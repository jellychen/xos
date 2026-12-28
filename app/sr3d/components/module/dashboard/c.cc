/**
 * @file c.cc
 * @brief Coordinate camera gestures through document-local subscriptions.
 */

#include "c.h"
#include "app/sr3d/event/frame-view.h"
#include "frame-motion.h"
#include "framing.h"
#include "menu/v.h"

#include "components/ui/backend/pointer-event.h"
#include "app/sr3d/event/basis.h"
#include "app/sr3d/event/navigation.h"

#include <algorithm>
#include <cmath>

namespace XOS::Sr3d::Detail {

/**
 * @brief Listen to camera policy and operations for the mounted document.
 * @param events Owner of the window subscriptions.
 * @param surface Native animation and popup host.
 */
CameraController::CameraController(
    const std::shared_ptr<WindowEvents>& events,
    UI::ElementGroup&                    surface)
    : surface_(surface), camera_(events, false), send_(ActionPublisher(events)), events_(events) {
    finish_  = events->Subscribe<FinishNavigation>([this](const FinishNavigation&) {
        if (turning_ || scrolling_ || tracking_) {
            Finish();
        }
    });
    restore_ = events->Subscribe<RestoreCamera>([this](const RestoreCamera& change) {
        Finish();
        auto pose = change.pose_;
        if (!standard_views_) {
            pose.axis_view_ = 0;
        }
        camera_.Replay(pose);
    });
    policy_  = events->Subscribe<NavigationChanged>([this](const NavigationChanged& policy) {
        if (policy.reset_history_ || enabled_ != policy.enabled_ || hand_ != policy.hand_ ||
            standard_views_ != policy.standard_views_ || animate_ != policy.animate_) {
            Finish();
        }
        enabled_   = policy.enabled_;
        hand_      = policy.hand_;
        actions_   = policy.actions_;
        surface_click_ = policy.surface_click_;
        standard_views_ = policy.standard_views_;
        if (!standard_views_ && camera_.Get().axis_view_) {
            auto pose       = camera_.Get();
            pose.axis_view_ = 0;
            camera_.Replay(pose);
        }
        animate_   = policy.animate_;
        if (policy.reset_history_) {
            camera_.ClearHistory();
        }
    });
    edits_   = events->Subscribe<CameraEdit>([this](const CameraEdit& edit) { Edit(edit); });
    commands_ =
        ListenActions(*events, [this](Command command, int value) { Handle(command, value); });
}

/**
 * @brief Stop the frame callback before the surface is detached.
 */
CameraController::~CameraController() {
    Finish();
}

/**
 * @brief Route free camera operations while leaving geometry history to the document.
 * @param command User intent delivered on the UI sequence.
 * @param value Signed axis index or nonzero for redo.
 */
void CameraController::Handle(Command command, int value) {
    switch (command) {
    case Command::VIEW_FRAME:
        if (const auto events = events_.lock(); enabled_ && events) {
            events->Publish(FrameView{value != 0});
        }
        break;
    case Command::VIEW_HISTORY:
        Finish();
        send_(Command::DOCUMENT_HISTORY, value);
        break;
    case Command::ORBIT:
        if (enabled_) {
            Finish();
        }
        break;
    case Command::PROJECTION:
        if (enabled_ && (turning_ || camera_.Get().axis_view_)) {
            Finish();
            auto pose       = camera_.Get();
            pose.axis_view_ = 0;
            camera_.Replay(pose);
        }
        break;
    case Command::VIEW_AXIS:
    case Command::VIEW_DIRECTION:
        if (enabled_) {
            SelectAxis(value, command == Command::VIEW_AXIS);
        }
        break;
    default: break;
    }
}

/**
 * @brief Commit an interrupted drag, wheel burst or animated transition exactly once.
 */
void CameraController::Finish() {
    if (turning_ || scrolling_ || tracking_) {
        surface_.SetAnimationLoop({});
    }
    turning_ = scrolling_ = dragging_ = panel_ = tracking_ = false;
    menu_pending_                                          = false;
    motion_                                                = {};
    pan_span_                                              = {};
    destination_.reset();
    camera_.Finish();
}

/**
 * @brief Start fresh at the world origin and discard the previous camera history.
 * @param scale World units per fitted camera unit.
 */
void CameraController::ResetModel(float scale) {
    Finish();
    review_origin_.reset();
    camera_.SetRecording(true);
    fit_ = scale;
    camera_.Reset();
    camera_.ClearHistory();
}

/**
 * @brief Apply one panel edit through the same camera used by canvas gestures.
 * @param edit Window-scoped operation.
 */
void CameraController::Edit(const CameraEdit& edit) {
    if (!enabled_) {
        return;
    }
    using Kind = CameraEdit::Kind;
    switch (edit.kind_) {
    case Kind::BEGIN:
        Finish();
        camera_.Begin();
        start_ = camera_.Get();
        panel_ = true;
        break;
    case Kind::DRAG:
        if (panel_) {
            Track(edit.value_, edit.polar_);
        }
        break;
    case Kind::CANCEL:
        if (panel_) {
            Finish();
        }
        break;
    case Kind::FINISH:
        if (panel_) {
            Release();
        }
        break;
    case Kind::ORIENT:
        Finish();
        camera_.Orient(edit.value_, edit.polar_);
        break;
    case Kind::ZOOM:
        if (!panel_) {
            Finish();
        }
        camera_.SetZoom(edit.value_);
        break;
    case Kind::STEP:
        Finish();
        camera_.Step(edit.value_);
        break;
    case Kind::RESET:
        Finish();
        camera_.Reset();
        break;
    case Kind::HISTORY:
        Finish();
        send_(Command::DOCUMENT_HISTORY, edit.value_ != 0);
        break;
    }
}

/**
 * @brief Reflect the grab state without affecting the cursors of floating controls.
 * @return Open or closed hand while the pan tool is active.
 */
std::string_view CameraController::Cursor() const noexcept {
    if (dragging_ && pan_span_[0] > 0) {
        return "grabbing";
    }
    return enabled_ && hand_ ? "grab" : "auto";
}

/**
 * @brief Capture the starting pose and always derive motion from the original press.
 * @param event Local pointer data including the physical Control modifier.
 * @param size Logical canvas dimensions at the current event.
 * @return True for an accepted gesture, including its cancellation.
 */
bool CameraController::Pointer(const UI::PointerEvent& event, SkSize size) {
    using Type = UI::PointerEvent::Type;
    if (!enabled_ || size.isEmpty()) {
        return false;
    }
    if (event.type_ == Type::DOWN) {
        using Button       = UI::PointerEvent::Button;
        const bool primary = event.button_ == Button::PRIMARY && !event.control_;
        const bool middle  = event.button_ == Button::MIDDLE;
        if (primary && !hand_) {
            return false;
        }
        Finish();
        camera_.Begin();
        dragging_ = true;
        menu_pending_ =
            event.button_ == Button::SECONDARY && !event.extend_selection_ && !event.control_;
        start_    = camera_.Get();
        press_    = {event.x_, event.y_};
        size_     = size;
        pan_span_ = {};
        if (middle || primary || event.extend_selection_) {
            const auto frame = FreeCameraFrame(size, frame_span_);
            pan_span_        = {
                frame.width() * start_.radius_ * fit_, frame.height() * start_.radius_ * fit_};
        }
        return true;
    }
    if (event.type_ == Type::SCROLL && !dragging_) {
        // Some window systems route Shift + wheel to the horizontal axis.
        const bool anchored = event.extend_selection_;
        const auto wheel    = anchored && event.scroll_y_ == 0 ? event.scroll_x_ : event.scroll_y_;
        const auto delta    = event.ResolveScrollDistance(wheel, size.height());
        if (delta != 0 && std::isfinite(delta)) {
            zoom_anchor_ =
                anchored
                    ? ZoomAnchor(event.x_, event.y_, size.width(), size.height(), fit_, frame_span_)
                    : std::array<float, 2>{};
            Scroll(delta);
        }
        return true;
    }
    if (!dragging_) {
        return false;
    }
    if (event.type_ == Type::MOVE || event.type_ == Type::UP) {
        const float dx = event.x_ - press_.x();
        const float dy = event.y_ - press_.y();
        /*
         * Ignore small pointer jitter until release. Once rotation starts it
         * owns the entire gesture, even if the pointer returns to the press.
         */
        if (menu_pending_) {
            constexpr float kDragThreshold = 4;
            if (std::hypot(dx, dy) < kDragThreshold) {
                if (event.type_ == Type::UP) {
                    Finish();
                    if (const auto events = events_.lock()) {
                        if (surface_click_) {
                            send_(*surface_click_, 0);
                            return true;
                        }
                        ShowDashboardMenu(surface_, press_, events, actions_, animate_);
                    }
                }
                return true;
            }
            menu_pending_ = false;
        }
        Track(dx / size_.width(), dy / size_.height());
    }
    if (event.type_ == Type::CANCEL) {
        Finish();
    } else if (event.type_ == Type::UP) {
        Release();
    }
    return true;
}

/**
 * @brief Share one display clock and history transaction across a wheel burst.
 * @param distance Signed wheel or trackpad distance in logical points.
 */
void CameraController::Scroll(double distance) {
    if (!std::isfinite(distance) || distance == 0) {
        return;
    }
    if (!scrolling_) {
        Finish();
        camera_.Begin();
        scrolling_ = true;
        zoom_      = ZoomMotion(camera_.Get().Zoom());
        surface_.SetAnimationLoop(
            WindowEvents::Continue([this, previous = -1. / 120](double elapsed) mutable {
                const auto seconds = elapsed - previous;
                previous           = elapsed;
                scroll_idle_ += seconds;
                if (!zoom_.Settled()) {
                    camera_.SetZoom(zoom_.Advance(seconds), zoom_anchor_);
                }
                if (scrolling_ && scroll_idle_ >= .3 && zoom_.Settled()) {
                    Finish();
                }
            }));
    }
    scroll_idle_ = 0;
    zoom_.Scroll(distance);
    if (!animate_) {
        camera_.SetZoom(zoom_.Advance(1.), zoom_anchor_);
    }
}

/**
 * @brief Feed canvas and panel rotation into one frame-paced response.
 * @param dx Horizontal displacement in full turns.
 * @param dy Vertical displacement in half turns.
 */
void CameraController::Track(float dx, float dy) {
    if (!animate_ || pan_span_[0] > 0) {
        camera_.Drag(start_, dx, dy, pan_span_);
        return;
    }
    motion_.Aim(dx, dy);
    if (tracking_ || motion_.Settled()) {
        return;
    }
    tracking_ = true;
    /*
     * The display clock reports zero on its first tick. Give that tick a
     * small head start so even a one-frame drag has visible feedback.
     */
    surface_.SetAnimationLoop(
        WindowEvents::Continue([this, previous = -1. / 120](double elapsed) mutable {
            const auto offset = motion_.Advance(elapsed - previous);
            previous          = elapsed;
            camera_.Drag(start_, offset[0], offset[1]);
            if (tracking_ && motion_.Settled()) {
                tracking_ = false;
                surface_.SetAnimationLoop({});
                if (!dragging_ && !panel_) {
                    Finish();
                }
            }
        }));
}

/**
 * @brief Coalesce the release and its deceleration into a single undo step.
 */
void CameraController::Release() {
    dragging_ = panel_ = false;
    if (!tracking_) {
        Finish();
    }
}

/**
 * @brief Recenter and dolly with one interruptible history transaction.
 * @param bounds World-space minimum and maximum corners.
 * @param size Logical viewport size.
 * @param perspective Whether the current lens has perspective foreshortening.
 */
void CameraController::Frame(
    const std::array<std::array<float, 3>, 2>& bounds,
    SkSize                                     size,
    bool                                       perspective,
    bool                                       initialText,
    std::optional<OrbitPose>                   orientation,
    bool                                       firstMesh) {
    if (!enabled_ || size.isEmpty() || dragging_) {
        return;
    }
    const auto from = camera_.Get();
    if (firstMesh) {
        // A first fit is the document's initial pose, not a separate undoable pan.
        Finish();
        camera_.Replay(FittedPose(
            from, bounds, size.width(), size.height(), fit_, perspective, frame_span_));
        return;
    }
    if (orientation) {
        Finish();
        camera_.FramePose(FittedPose(
            *orientation, bounds, size.width(), size.height(), fit_, perspective, frame_span_));
        return;
    }
    if (initialText) {
        Finish();
        // Face the XY lettering at a shallow angle so the depth and rim are visible.
        auto pose = FittedPose(
            {-9, 25}, bounds, size.width(), size.height(), fit_, perspective, frame_span_);
        pose.radius_ = std::min(OrbitPose::kMaxRadius, pose.radius_ * 1.15f);
        camera_.Replay(pose);
        return;
    }
    const auto to =
        FittedPose(from, bounds, size.width(), size.height(), fit_, perspective, frame_span_);
    if (destination_ == to) {
        return;
    }
    Finish();
    if (!animate_ || from == to) {
        camera_.Frame(to.target_, to.radius_);
        return;
    }
    camera_.Begin();
    turning_     = true;
    destination_ = to;
    surface_.SetAnimationLoop(WindowEvents::Continue(
        [this, motion = FrameMotion(from, to, fit_, frame_span_)](double elapsed) {
            const auto pose = motion.At(elapsed);
            camera_.Frame(pose.target_, pose.radius_);
            if (elapsed >= motion.Duration()) {
                Finish();
            }
        }));
}

/**
 * @brief Take the shorter angular path and honor the native reduced-motion setting.
 * @param axis Signed world axis selected by a window-local request.
 * @param toggle Allow a repeated gizmo click to reverse the view.
 */
void CameraController::SelectAxis(int axis, bool toggle) {
    Finish();
    const auto from = camera_.Get();
    auto to = toggle ? AxisView(from, axis) : DirectionView(from, axis);
    if (!standard_views_) {
        to.axis_view_ = 0;
    }
    if (!animate_ || from == to) {
        camera_.FramePose(to);
        return;
    }
    camera_.Begin();
    turning_ = true;

    /*
     * Keep the original view command in each frame's ancestry. Camera observers cannot
     * start the same command again, but consecutive frame updates remain independent.
     */
    surface_.SetAnimationLoop(WindowEvents::Continue([this, from, to](double elapsed) {
        const float t           = std::clamp(static_cast<float>(elapsed / .21), 0.f, 1.f);
        const float progress    = t * t * (3 - 2 * t);
        const auto  interpolate = [progress](float start, float end) {
            return start + std::remainder(end - start, 360.f) * progress;
        };
        auto pose = from;
        pose.heading_ = interpolate(from.heading_, to.heading_);
        pose.polar_ = interpolate(from.polar_, to.polar_);
        pose.roll_ = interpolate(from.roll_, to.roll_);
        // Set the temporary orthographic policy only once, on the exact endpoint.
        camera_.FramePose(t >= 1.f ? to : pose);
        if (t >= 1) {
            Finish();
        }
    }));
}

}
