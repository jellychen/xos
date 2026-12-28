/**
 * @file v.h
 * @brief Present one transient directional menu in the active dashboard.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_DASHBOARD_VIEW_WHEEL_V_H
#define APP_SR3D_COMPONENTS_MODULE_DASHBOARD_VIEW_WHEEL_V_H

#include "app/sr3d/event/command.h"
#include "common/thread/sequenced-task-runner.h"
#include "components/ui/backend/window.h"
#include "components/ui/view/animation/animation-handle.h"
#include "components/ui/view/base/element-group.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Keep keyboard and pointer state local to one window. Only confirmation
 *        publishes a camera command, with no direct reference to the renderer.
 */
class DashboardViewWheel final {
public:

    /**
     * @brief Bind the menu to the persistent window overlay.
     * @param surface Overlay host owned by the enclosing workspace.
     * @param send Window-local event publisher.
     */
    DashboardViewWheel(UI::ElementGroup& surface, const Dispatch& send);
    ~DashboardViewWheel();
    /**
     * @brief End a transient gesture when the layout or workspace changes.
     * @param canvas Current free-camera region or an empty rectangle when disabled.
     * @param animate Whether the window permits motion.
     */
    void Present(const SkRect& canvas, bool animate);
    /**
     * @brief Track window coordinates without stealing ordinary dashboard drags.
     * @param phase Native pointer boundary or input notification.
     * @param event Untransformed client coordinates.
     */
    void Pointer(UI::Window::PointerPhase phase, const UI::PointerEvent& event);
    /**
     * @brief Open, confirm or cancel a held Q gesture.
     * @param key Shortcut left unconsumed by focused controls.
     * @param tapRunner In mesh editing, defer opening until the hold threshold or a pointer flick.
     * @return True if handled by the menu.
     */
    [[nodiscard]] bool HandleKey(
        const UI::KeyEvent& key, const Common::SequencedTaskRunner* tapRunner = nullptr);
    /**
     * @brief Abandon an outstanding selection when the window loses focus.
     */
    void Cancel();

private:

    /**
     * @brief Mount the declaration or reverse the in-flight exit animation.
     */
    void Open();
    /**
     * @brief Crossfade two neighboring highlights without rebuilding the menu.
     * @param sector Clockwise sector or -1 for the neutral hub.
     */
    void Highlight(int sector);
    /**
     * @brief Fade out and remove the layer after its final display frame.
     * @param confirm Publish the selected axis when outside the neutral hub.
     */
    void Close(bool confirm);

    /**
     * @brief Persistent overlay host and window event route.
     */
    UI::ElementGroup& surface_;
    Dispatch          send_;
    /**
     * @brief Placement and unscaled hit testing in logical window points.
     */
    SkRect  canvas_  = SkRect::MakeEmpty();
    SkPoint pointer_ = {};
    SkPoint center_  = {};
    /**
     * @brief Require intentional movement when the wheel had to shift at a canvas edge.
     */
    SkPoint press_           = {};
    bool    awaiting_motion_ = false;
    float   scale_           = 1;
    /**
     * @brief Press latch also suppresses repeats after Escape.
     */
    Common::TaskTicket hold_timer_;
    bool tap_pending_ = false;
    bool held_     = false;
    bool active_   = false;
    bool dragging_ = false;
    bool animate_  = true;
    int  sector_   = -1;
    /**
     * @brief The parent owns the live menu only until the exit track finishes.
     */
    std::weak_ptr<UI::ElementGroup> layer_;
    UI::AnimationHandle             transition_;
};

}

#endif
