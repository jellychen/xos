/**
 * @file c.h
 * @brief Subscribe to view commands and retain the camera for one document.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_DASHBOARD_C_H
#define APP_SR3D_COMPONENTS_MODULE_DASHBOARD_C_H

#include "spherical-camera.h"
#include "orbit-motion.h"
#include "view-fit.h"
#include "app/sr3d/event/action.h"
#include "app/sr3d/event/viewport-actions.h"
#include "components/ui/view/base/element-group.h"

#include <optional>
#include <string_view>

namespace XOS::Sr3d::Detail {

/**
 * @brief Own camera input and gesture history while the editor surface is mounted.
 */
class CameraController final {
public:

    /**
     * @brief Subscribe without referencing the gizmo, renderer or window controller.
     * @param events Per-window bus for commands, navigation policy and camera updates.
     * @param surface Persistent native host for the popup and animation clock.
     */
    CameraController(const std::shared_ptr<WindowEvents>& events, UI::ElementGroup& surface);

    /**
     * @brief Stop the clock before releasing the camera.
     */
    ~CameraController();

    [[nodiscard]] bool PointerDown() const noexcept { return dragging_; }

    /**
     * @brief Match cursor feedback to the primary tool and active drag.
     * @return Native canvas cursor keyword.
     */
    [[nodiscard]] std::string_view Cursor() const noexcept;

    /**
     * @brief Handle captured viewport rotation, hand panning and wheel zoom.
     * @param event Input relative to the canvas.
     * @param size Canvas dimensions in logical points.
     * @return True to retain native capture or consume a zoom delta.
     */
    bool Pointer(const UI::PointerEvent& event, SkSize size);

    /**
     * @brief Commit a grab, wheel burst or animated axis change once.
     */
    void Finish();
    /**
     * @brief Reset orbit history for a newly opened mesh.
     * @param scale World units per fitted camera unit.
     */
    void ResetModel(float scale);

    /**
     * @brief Temporarily frame a real finding and preserve the original free camera.
     * @param bounds Padded world bounds, absent to return to the saved camera.
     * @param size Current drawable area in logical points.
     * @param perspective Whether perspective projection is active.
     * @param animateReturn Ease back only for an explicit user dismissal.
     */
    void ReviewSite(
        const std::optional<std::array<std::array<float, 3>, 2>>& bounds,
        SkSize                                                    size,
        bool                                                      perspective,
        bool                                                      animateReturn);

    /**
     * @brief Keep input geometry aligned with the lens installed by the dashboard.
     * @param span Short side of the fitted target plane in scene units.
     */
    void SetFrameSpan(float span) noexcept {
        frame_span_ = span;
    }

    /** @brief Follow this window's reduced-motion and edit-mode policy. */
    [[nodiscard]] bool AnimateProjection() const noexcept {
        return animate_ && standard_views_;
    }

    /**
     * @brief Animate the active selection into view without changing viewing direction.
     * @param bounds World-space low and high corners.
     * @param size Positive viewport dimensions in logical points.
     * @param perspective True for perspective projection.
     */
    void Frame(
        const std::array<std::array<float, 3>, 2>& bounds,
        SkSize                                     size,
        bool                                       perspective,
        bool                                       initialText = false,
        std::optional<OrbitPose>                   orientation = {},
        bool                                       firstMesh = false);

private:
    std::optional<Command> surface_click_;
    bool standard_views_{};

    /**
     * @brief Respond to camera actions only.
     * @param command User intent.
     * @param value Signed axis number or history direction.
     */
    void Handle(Command command, int value);

    /**
     * @brief Apply a precision panel request.
     * @param edit Requested operation and values.
     */
    void Edit(const CameraEdit& edit);

    /**
     * @brief Accumulate one scroll sample without restarting the display clock.
     * @param distance Signed wheel or trackpad distance in logical points.
     */
    void Scroll(double distance);

    /**
     * @brief Track a press-relative drag using the display clock for rotation.
     * @param dx Horizontal displacement in full turns.
     * @param dy Vertical displacement in half turns.
     */
    void Track(float dx, float dy);

    /**
     * @brief Keep the gesture open until all pending rotation is visible.
     */
    void Release();

    /**
     * @brief Snap directly or animate to an axis according to the window policy.
     * @param axis Signed world axis from one through three.
     * @param toggle Allow a repeated gizmo click to reverse the view.
     */
    void SelectAxis(int axis, bool toggle);

    /**
     * @brief The mounting surface outlives this controller.
     */
    UI::ElementGroup& surface_;

    /**
     * @brief Single authoritative camera for the mounted viewport.
     */
    SphericalCamera camera_;

    /**
     * @brief Original pose retained across issue categories, including orientation and zoom.
     */
    std::optional<OrbitPose> review_origin_;

    /**
     * @brief Initial camera and pointer coordinates remain fixed over the entire grab.
     */
    OrbitPose start_;
    /** @brief Coalesce repeated focus requests until this flight ends or is interrupted. */
    std::optional<OrbitPose> destination_;
    SkPoint                  press_{0, 0};
    SkSize                   size_{0, 0};
    std::array<float, 2>     pan_span_{};
    /**
     * @brief Scale pan distances without rescaling scene geometry.
     */
    float       fit_ = 1;
    /**
     * @brief Current lens extent before orbit distance and scene scale are applied.
     */
    float frame_span_ = kFrameSpan;
    OrbitMotion motion_;
    /**
     * @brief Pending logarithmic zoom and idle time in seconds since the last wheel sample.
     */
    ZoomMotion zoom_;
    /**
     * @brief Latest pointer location in unit-radius target-plane coordinates.
     */
    std::array<float, 2> zoom_anchor_{};
    double               scroll_idle_ = 0;
    bool                 tracking_    = false;
    bool                 panel_       = false;
    bool                 dragging_    = false;
    bool                 scrolling_   = false;

    /**
     * @brief Forward unhandled history actions without calling another module.
     */
    Dispatch send_;
    /**
     * @brief A popup must not prolong the lifetime of the owning document.
     */
    std::weak_ptr<WindowEvents> events_;
    /**
     * @brief A secondary click is eligible only until its first drag sample.
     */
    bool menu_pending_ = false;
    /**
     * @brief Window-local permissions, refreshed after selection and workspace changes.
     */
    ViewportActions actions_;

    /**
     * @brief Current navigation policy and display clock ownership.
     */
    bool hand_    = false;
    bool enabled_ = false;
    bool animate_ = false;
    bool turning_ = false;

    /**
     * @brief Release input listeners before destroying any state used by callbacks.
     */
    Subscriber::Subscription policy_;
    Subscriber::Subscription commands_;
    Subscriber::Subscription edits_;
    Subscriber::Subscription restore_;
    Subscriber::Subscription finish_;
};

}

#endif
