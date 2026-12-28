/**
 * @file spherical-camera.cc
 * @brief Map orbit gestures to continuous spherical camera poses.
 */

#include "spherical-camera.h"

#include "app/sr3d/event/basis.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace XOS::Sr3d::Detail {

/**
 * @brief Bind the application-thread event bus.
 * @param events Shared document event bus.
 * @param standalone Keep a private history when there is no document controller.
 */
SphericalCamera::SphericalCamera(std::shared_ptr<WindowEvents> events, bool standalone)
    : events_(std::move(events)) {
    if (standalone) {
        history_.emplace();
    }
}

/**
 * @brief Close any previous gesture before accepting a new press.
 */
void SphericalCamera::Begin() {
    Finish();
    editing_ = true;
}

/**
 * @brief Commit at most one pose for the entire pointer capture.
 */
void SphericalCamera::Finish() {
    if (std::exchange(editing_, false)) {
        Record();
    }
}

/**
 * @brief Wrap both axes only when publishing the final orientation.
 * @param heading Relative azimuth in degrees.
 * @param polar Signed polar angle in degrees.
 */
void SphericalCamera::Orient(float heading, float polar) {
    if (!std::isfinite(heading) || !std::isfinite(polar)) {
        return;
    }
    Apply(
        {std::remainder(heading, 360.f),
         std::remainder(polar, 360.f),
         pose_.radius_,
         pose_.target_,
         pose_.roll_});
}

/**
 * @brief Compute an eye on a Z-up sphere centered at the requested world point.
 * @param pose Target and orientation.
 * @param distance World-space radius.
 * @return Absolute eye coordinates.
 */
std::array<float, 3> SphericalCamera::Position(const OrbitPose& pose, float distance) noexcept {
    const auto eye = BasisFor(pose).eye_;
    return {
        pose.target_[0] + eye[0] * distance,
        pose.target_[1] + eye[1] * distance,
        pose.target_[2] + eye[2] * distance};
}

/**
 * @brief Resolve one drag sample from the pointer-down state without accumulating drift.
 * @param start Initial pose.
 * @param dx Signed displacement as a fraction of the viewport width.
 * @param dy Signed displacement as a fraction of the viewport height.
 * @param span Target-plane width and height for panning, or zero for rotation.
 */
void SphericalCamera::Drag(const OrbitPose& start, float dx, float dy, std::array<float, 2> span) {
    if (!std::isfinite(dx) || !std::isfinite(dy)) {
        return;
    }
    /*
     * Move the target in the original screen plane or rotate through the poles.
     * Both axes wrap continuously, including when capture leaves the viewport.
     */
    auto next = start;
    if (span[0] > 0 && span[1] > 0) {
        const auto basis = BasisFor(start);
        for (int i = 0; i < 3; ++i) {
            next.target_[i] += dy * span[1] * basis.up_[i] - dx * span[0] * basis.right_[i];
        }
    } else {
        if (dx == 0 && dy == 0 && pose_.axis_view_ == start.axis_view_) {
            return Apply(start);
        }
        next.axis_view_ = 0;
        next.heading_ = std::remainder(start.heading_ - 360 * dx, 360.f);
        next.polar_   = std::remainder(start.polar_ - 180 * dy, 360.f);
    }
    Apply(next);
}

/**
 * @brief Use a distance ratio rather than a fixed linear world-space delta.
 * @param fraction Slider position from far to near.
 * @param anchor Signed right/up displacement on the fitted target plane.
 */
void SphericalCamera::SetZoom(float fraction, std::array<float, 2> anchor) {
    if (!std::isfinite(fraction)) {
        return;
    }
    const float radius = OrbitPose::RadiusAtZoom(fraction);
    const auto  basis  = BasisFor(pose_);
    auto        target = pose_.target_;
    for (int i = 0; i < 3; ++i) {
        target[i] +=
            (pose_.radius_ - radius) * (anchor[0] * basis.right_[i] + anchor[1] * basis.up_[i]);
    }
    Frame(target, radius);
}

/**
 * @brief Apply translation and distance in one event so overlays never see a partial pose.
 * @param target World position of the new orbit pivot.
 * @param radius Eye distance relative to the original fit.
 */
void SphericalCamera::Frame(const std::array<float, 3>& target, float radius) {
    auto next    = pose_;
    next.radius_ = radius;
    next.target_ = target;
    Apply(next);
}

/**
 * @brief Match the proportional zoom buttons at the current distance.
 * @param factor Positive distance multiplier.
 */
void SphericalCamera::Step(float factor) {
    if (factor > 0 && std::isfinite(factor)) {
        Frame(pose_.target_, pose_.radius_ * factor);
    }
}

/**
 * @brief Restore the original camera without changing projection type.
 */
void SphericalCamera::Reset() {
    Finish();
    Apply({});
}

/**
 * @brief Write the live pose and publish it independently of the panel layout.
 * @param next Finite pose in the orbit coordinate system.
 */
void SphericalCamera::Apply(OrbitPose next) {
    if (!std::isfinite(next.heading_) || !std::isfinite(next.polar_) ||
        !std::isfinite(next.radius_) ||
        !std::ranges::all_of(next.target_, [](float v) { return std::isfinite(v); })) {
        return;
    }
    next.radius_ = std::clamp(next.radius_, OrbitPose::kMinRadius, OrbitPose::kMaxRadius);
    if (pose_ == next) {
        return;
    }
    pose_ = next;
    if (!editing_) {
        Record();
    }
    events_->Publish(CameraChanged(pose_));
}

/**
 * @brief Send exactly one entry per finished gesture.
 */
void SphericalCamera::Record() {
    if (committed_ == pose_) {
        return;
    }
    const CameraItem item{committed_, pose_};
    committed_ = pose_;
    if (!recording_) {
        return;
    }
    if (history_) {
        history_->Push(item);
    } else {
        events_->Publish(item);
    }
}

/**
 * @brief Apply an existing camera entry without recording a new edit.
 * @param pose Previous or next committed state.
 */
void SphericalCamera::Replay(const OrbitPose& pose) {
    editing_ = false;
    pose_ = committed_ = pose;
    events_->Publish(CameraChanged(pose_));
}

/**
 * @brief Traverse the standalone camera history.
 * @param redo Whether to move forward.
 * @return True if an entry was available.
 */
bool SphericalCamera::Restore(bool redo) {
    const auto* item = !editing_ && history_ ? history_->Step(redo) : nullptr;
    if (!item) {
        return false;
    }
    Replay(redo ? item->after_ : item->before_);
    return true;
}

/**
 * @brief Establish the current pose as a new history boundary.
 */
void SphericalCamera::ClearHistory() {
    editing_   = false;
    committed_ = pose_;
    if (!recording_) {
        return;
    }
    if (history_) {
        history_->Clear();
    }
}

}
