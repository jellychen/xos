/**
 * @file v.h
 * @brief Keep the inspector drag target mounted across workspace changes.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_WORKSPACE_DIVIDER_V_H
#define APP_SR3D_COMPONENTS_MODULE_WORKSPACE_DIVIDER_V_H

#include "components/ui/view/base/element.h"

#include <chrono>
#include "app/sr3d/event/window.h"
#include "app/sr3d/historical/items/restore-pane.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Shared logical bounds for the renderer and its workspace overlays.
 */
struct WorkspaceBounds {
    /**
     * @brief Visible canvas excluding the divider hit area.
     */
    SkRect canvas_ = SkRect::MakeEmpty();
    /**
     * @brief Combined scene tree, properties and action area.
     */
    SkRect inspector_ = SkRect::MakeEmpty();
};

/**
 * @brief Resize the inspector in logical points independently of workflow state.
 */
class WorkspaceDivider final : public UI::Element {
public:

    /**
     * @brief Install a transparent, keyboard accessible resize target for either axis.
     */
    explicit WorkspaceDivider(
        const std::shared_ptr<WindowEvents>& events,
        PaneAxis                             axis = PaneAxis::SIDEBAR_WIDTH);

    /**
     * @brief Fit the preferred panel width without losing it in a narrow window.
     * @param size Available client area in points.
     * @param trailing Reserved width after the inspector, including its gutter.
     * @return Matching rectangles for both sides of the divider.
     */
    [[nodiscard]] WorkspaceBounds Arrange(SkSize size, float trailing = 0, bool collapsed = false);

    /** @brief Bind the current scene subtree and fit it within the inspector. */
    void
    ArrangeScene(const SkRect& inspector, const std::shared_ptr<UI::Element>& scene, float natural);

private:

    /** @brief Refresh the divider and the scene without remounting tool controls. */
    void LayoutPane();

    /**
     * @brief Move the panel and its resize handle in the same layout pass.
     * @param extent Displayed height in logical points.
     */
    void LayoutScene(float extent);
    /** @brief Resolve automatic sizing and window constraints. */
    [[nodiscard]] float Extent() const;
    /** @brief Zero height resumes automatic scene sizing. */
    [[nodiscard]] float        DefaultExtent() const;
    PaneAxis                   axis_;
    std::weak_ptr<UI::Element> scene_;
    float                      natural_ = 0;
    float                      minimum_ = 0;

    /**
     * @brief Apply the panel limits and schedule one layout on the UI clock.
     * @param extent Requested size in points.
     */
    void Resize(float extent);
    /**
     * @brief Track a captured drag and recognize a stationary double click.
     * @param event Pointer event in local points.
     * @return True for handled divider gestures.
     */
    bool OnPointer(const UI::PointerEvent& event) override;
    /**
     * @brief Move with arrows or reset with Enter.
     * @param event Platform independent keyboard command.
     * @return Whether this control handled the command.
     */
    bool OnTextInput(const UI::TextInputEvent& event) override;
    /**
     * @brief Original inspector width in points.
     */
    static constexpr float kDefaultWidth = 296;
    /**
     * @brief Last user choice and currently available extent in points.
     */
    std::weak_ptr<WindowEvents> events_;
    Subscriber::Subscription    restore_;

    /**
     * @brief Only the vertical divider follows the current window's disclosure frames.
     */
    Subscriber::Subscription disclosure_;
    float                    initial_ = kDefaultWidth;
    /**
     * @brief Publish only a completed preference change.
     */
    void  Commit();
    float preferred_ = kDefaultWidth;

    /**
     * @brief Space beyond the inspector excluded from horizontal dragging, in points.
     */
    float trailing_ = 0;
    float maximum_   = kDefaultWidth;
    /**
     * @brief Captured pointer offset and click origin in client points.
     */
    float   grab_  = 0;
    SkPoint press_ = SkPoint::Make(0, 0);
    /**
     * @brief Completion time of the last stationary click.
     */
    std::chrono::steady_clock::time_point click_;
    /**
     * @brief Capture and click eligibility for the current gesture.
     */
    bool dragging_ = false;
    bool moved_    = false;
};

}

#endif
