/**
 * @file v.h
 * @brief Own the center viewport independently of the application shell.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_DASHBOARD_V_H
#define APP_SR3D_COMPONENTS_MODULE_DASHBOARD_V_H

#include "m.h"
#include <chrono>
#include "renderer.h"
#include "c.h"
#include "app/sr3d/event/camera.h"
#include "app/sr3d/event/window.h"
#include "components/ui/view/base/element-group.h"

namespace XOS::Sr3d::Detail {
class FindingMarker;
class LightHint;
class TraceView;

/**
 * @brief Retain the viewport through inspector edits, menus and toolbar changes.
 */
class DashboardView final : public UI::ElementGroup {
public:

    /**
     * @brief Update the backing plate without replacing the GPU views.
     */
    void RefreshAppearance();

    /**
     * @brief Subscribe to the owning document on its UI thread.
     * @param events Window-local bus. Publishers never hold a renderer handle.
     */
    explicit DashboardView(const std::shared_ptr<WindowEvents>& events, bool sample = true);

    /**
     * @brief Attach the camera to the transparent front hit area below the tools.
     * @param input Mounted canvas overlay, replaced when the workspace is rebuilt.
     */
    void BindInput(UI::Element& input, UI::ElementGroup& controls);
    bool RigKey(const UI::KeyEvent& key) {
        return renderer_.RigKey(key, SkSize::Make(bounds_.width(), bounds_.height()));
    }
    void CancelRigTransform() { renderer_.CancelRigTransform(); }
    /** @brief Refresh dimensions for a live generator without rebinding the input layer. */
    void RefreshDimensions() { renderer_.PublishTransform(); }

    /** @brief Keep the captured hit layer mounted through earlier commits. */
    bool ToggleStrokeReference() { return renderer_.ToggleStrokeReference(); }
    [[nodiscard]] std::optional<glm::dvec3> StrokeCursor(int axis) const { return renderer_.StrokeCursor(axis); }
    [[nodiscard]] std::optional<PlaneFrame> CameraPlane() const { return renderer_.CameraPlane(); }
    [[nodiscard]] std::optional<SkPoint> SurfaceGrip(SkRect canvas) const {
        auto grip = renderer_.SurfaceGrip(SkSize::Make(canvas.width(), canvas.height()));
        if (grip) grip->offset(canvas.left(), canvas.top());
        return grip;
    }
    [[nodiscard]] SkRect SurfaceHandleBounds(SkRect canvas) const {
        return renderer_.SurfaceHandleBounds(SkSize::Make(canvas.width(), canvas.height()))
            .makeOffset(canvas.left(), canvas.top());
    }
    void SurfacePanelBounds(SkRect rect) {
        surface_card_ = rect;
        ShowSurfaceDimension();
    }
    [[nodiscard]] bool SurfaceContact() const noexcept {
        return controller_.PointerDown() || renderer_.SurfacePressed();
    }
    [[nodiscard]] bool HasContact() const noexcept {
        return renderer_.Brushing();
    }

    /**
     * @brief Fit the model and its registered overlays into a logical client rect.
     * @param bounds Reserved canvas slot in the main surface.
     * @param display Render-only document snapshot.
     * @param input Document selection and editing policy.
     */
    void
    Present(const SkRect& bounds, const DashboardDisplay& display, const ObjectInteraction& input);

    /**
     * @brief Check the GPU producer and request a retry while it attaches.
     * @param error Receives the last renderer failure when unavailable.
     * @return True for a live, error-free renderer.
     */
    [[nodiscard]] bool CheckFrame(std::string& error);

private:

    /**
     * @brief Apply the current lens and pose to the mounted view and all navigation gestures.
     */
    void RefreshCamera();
    void ShowSurfaceDimension();
    SkRect surface_card_ = SkRect::MakeEmpty();
    /** @brief Capture one primary-button ruler interaction after camera routing. */
    bool Measure(const UI::PointerEvent& event, SkSize size);
    /** @brief Update only the two anchors and the compact distance label. */
    void ShowRuler();

    /**
     * @brief Reproject the active diagnostic after a camera, lens or viewport change.
     */
    void ShowFinding();
    /** @brief Remove the readout after leaving the tool or modifying the scene. */
    void ClearRuler();

    bool                                  measuring_ = false;
    Ruler                                 ruler_;
    std::optional<SkPoint>                ruler_press_;
    std::chrono::steady_clock::time_point last_sample_{};
    Subscriber::Subscription              ruler_transform_;

    /**
     * @brief Area used to fit the current projection.
     */
    SkRect bounds_ = SkRect::MakeEmpty();
    /**
     * @brief Last successfully installed presentation.
     */
    DashboardDisplay display_;
    /**
     * @brief Clipped scene containing the live views and overlays.
     */
    std::shared_ptr<UI::Element> content_;
    /**
     * @brief Transparent screen-space feedback above the retained renderer.
     */
    std::shared_ptr<UI::Element> marquee_;
    /**
     * @brief Passive guide and window-local navigation subscription.
     */
    std::shared_ptr<FindingMarker> finding_;
    Subscriber::Subscription finding_subscription_;
    /** @brief Transient light feedback remains local to this viewport. */
    std::shared_ptr<TraceView> trace_;
    std::shared_ptr<LightHint> light_hint_;
    Subscriber::Subscription light_cancel_;
    /**
     * @brief Keep hover names synchronized with scene renames and locale changes.
     */
    Subscriber::Subscription light_names_;
    /**
     * @brief Free camera retained while inspection uses fixed registration.
     */
    OrbitPose pose_;
    /** @brief Projection is a display interpolation, never a camera history entry. */
    float       perspective_weight_ = 1.f;
    AnimationId projection_motion_{};
    void TransitionProjection();
    /**
     * @brief Route gestures and camera requests without sharing a mutable pose.
     */
    CameraController controller_;
    /**
     * @brief Editable scene retained independently of sidebar and toolbar rebuilds.
     */
    DashboardRenderer renderer_;
    /**
     * @brief Release the UI-thread subscription before the scene is destroyed.
     */
    Subscriber::Subscription camera_subscription_;
    /**
     * @brief Retain live lens previews only for the lifetime of the owning dashboard.
     */
    Subscriber::Subscription lens_subscription_;
    /**
     * @brief Frame requests share the same renderer and camera as pointing gestures.
     */
    Subscriber::Subscription frame_subscription_;
    Subscriber::Subscription light_frame_subscription_;
    /**
     * @brief Observe only committed imports for this window.
     */
    Subscriber::Subscription model_subscription_;
    Subscriber::Subscription primitive_subscription_;
    Subscriber::Subscription brush_preview_;
    Subscriber::Subscription brush_feedback_;
    Subscriber::Subscription viewport_hidden_;
    Subscriber::Subscription rebuild_subscription_;
};

}

#endif
