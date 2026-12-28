/**
 * @file spherical-camera.h
 * @brief Define the orbit camera and its per-document gesture history.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_DASHBOARD_SPHERICAL_CAMERA_H
#define APP_SR3D_COMPONENTS_MODULE_DASHBOARD_SPHERICAL_CAMERA_H

#include "app/sr3d/event/camera.h"
#include "app/sr3d/event/window.h"

#include <memory>
#include "app/sr3d/historical/history.h"
#include "app/sr3d/historical/items/camera.h"
#include <optional>

namespace XOS::Sr3d::Detail {

/**
 * @brief Retain the free camera across popup lifetimes and workflow changes.
 */
class SphericalCamera final {
public:
    /**
     * @brief Exclude navigation within a temporary inspection from the undo timeline.
     * @param enabled Whether to retain completed camera gestures.
     */
    void SetRecording(bool enabled) noexcept {
        recording_ = enabled;
    }


    /**
     * @brief Publish camera edits on a window-local bus.
     * @param events Shared UI-thread bus owned by this document.
     * @param standalone Retain a local stack only outside a dashboard.
     */
    explicit SphericalCamera(std::shared_ptr<WindowEvents> events, bool standalone = true);
    /**
     * @brief Apply a pose from the owning timeline.
     * @param pose Previously committed camera state.
     */
    void Replay(const OrbitPose& pose);

    /**
     * @brief Read the current pose, including a pending drag.
     * @return Borrowed pose valid until the next edit.
     */
    [[nodiscard]] const OrbitPose& Get() const noexcept {
        return pose_;
    }

    /**
     * @brief Begin coalescing pointer changes into one history entry.
     */
    void Begin();
    /**
     * @brief Commit a pending gesture on release or loss of capture.
     */
    void Finish();
    /**
     * @brief Apply a periodic orientation while preserving the lens and distance.
     * @param heading Degrees relative to the default view.
     * @param polar Signed degrees from positive Z.
     */
    void Orient(float heading, float polar);
    /**
     * @brief Rotate or pan from the press snapshot, independent of event rate.
     * @param start Camera at pointer down.
     * @param dx Horizontal displacement in viewport widths.
     * @param dy Vertical displacement in viewport heights.
     * @param span Horizontal and vertical target-plane extents for pan, zero for orbit.
     */
    void Drag(const OrbitPose& start, float dx, float dy, std::array<float, 2> span = {});
    /**
     * @brief Resolve the world-space position from a target and spherical angles.
     * @param pose Camera target and orientation.
     * @param distance Positive world-space distance to the target.
     * @return Camera eye in the same coordinate frame as the grid.
     */
    [[nodiscard]] static std::array<float, 3> Position(
        const OrbitPose& pose,
        float            distance) noexcept;
    /**
     * @brief Adjust distance using the logarithmic slider.
     * @param fraction Normalized value increasing toward the model.
     * @param anchor Screen-plane offset at unit radius, zero for panel zoom.
     */
    void SetZoom(float fraction, std::array<float, 2> anchor = {});

    /**
     * @brief Set an intermediate pose during a coherent framing gesture.
     * @param target Desired world-space orbit center.
     * @param radius Fitted eye distance multiplier.
     */
    void Frame(const std::array<float, 3>& target, float radius);
    /** @brief Apply orientation, roll and framing as one camera change. */
    void FramePose(const OrbitPose& pose) {
        Apply(pose);
    }
    /**
     * @brief Change the current distance by a proportional step.
     * @param factor Positive distance multiplier.
     */
    void Step(float factor);
    /**
     * @brief Restore the starting orientation and distance as one edit.
     */
    void Reset();
    /**
     * @brief Traverse committed camera gestures.
     * @param redo True for redo, false for undo.
     * @return Whether the view changed.
     */
    bool Restore(bool redo);
    /**
     * @brief Keep the camera while establishing a new document history boundary.
     */
    void ClearHistory();

private:

    /**
     * @brief Present a new pose and optionally commit a discrete action.
     * @param next Proposed pose.
     */
    void Apply(OrbitPose next);
    /**
     * @brief Record the current pose only if the gesture changed it.
     */
    void Record();
    /**
     * @brief Live pose and document event channel.
     */
    OrbitPose                     pose_;
    std::shared_ptr<WindowEvents> events_;
    /**
     * @brief Standalone cameras can use a private timeline. A mounted dashboard
     * emits completed gestures to its Aio history without retaining duplicates.
     */
    OrbitPose                          committed_;
    std::optional<History<CameraItem>> history_;
    bool                               editing_ = false;
    /**
     * @brief False only while the user is inspecting a temporary target.
     */
    bool recording_ = true;
};

}

#endif
