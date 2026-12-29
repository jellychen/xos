/**
 * @file sliding-pane.h
 * @brief Clip a fixed-width side panel while the neighboring page reflows.
 */

#ifndef XOS_UI_VIEW_CONTROLLER_CONTAINER_SLIDING_PANE_H
#define XOS_UI_VIEW_CONTROLLER_CONTAINER_SLIDING_PANE_H

#include "../../base/element-group.h"
#include <functional>

namespace XOS::UI {

/**
 * @brief A horizontal folding viewport. The parent drives a single reversible animation.
 */
class SlidingPane final : public ElementGroup {
public:

    /**
     * @brief Initialize the viewport without animating a page's first layout.
     * @param width Maximum logical width including any divider.
     * @param expanded Initial user preference.
     */
    SlidingPane(int width, bool expanded);

    /**
     * @brief Retarget an active transition from the current visible edge.
     * @param expanded Desired resting state.
     * @param motion Whether the application and system both allow motion.
     */
    void Show(bool expanded, bool motion);

    /**
     * @brief Continue a transition interrupted by replacement of a view tree.
     * @param previous Matching viewport from the previous layout.
     */
    void Resume(const SlidingPane& previous);

    /**
     * @brief Suspend a viewport without changing its expanded state.
     * @param available Whether this viewport can be presented.
     */
    void SetAvailable(bool available);

    /**
     * @brief Observe the initial width and every discrete change in logical units.
     * @param callback Geometry observer. Retain other elements weakly.
     */
    void SetOnExtentChanged(std::function<void(float)> callback);

    /**
     * @brief Notify a client before showing content or after a completed collapse.
     * @param callback Idempotent content preparation or release callback.
     */
    void SetOnPresentationChanged(std::function<void(bool)> callback);

    /**
     * @brief Whether this viewport is currently transitioning.
     * @return True when the sliding pane is animating.
     */
    [[nodiscard]] bool IsAnimating() const noexcept {
        return track_ != 0;
    }

private:

    /**
     * @brief Update the viewport and notify observers using the same rounded edge.
     * @param extent Logical width from zero through width_.
     */
    void Place(float extent);

    /**
     * @brief Complete the transition, removing hidden controls from keyboard navigation.
     */
    void Settle();

    /**
     * @brief Full and currently displayed widths in logical points.
     */
    const int width_;

    /**
     * @brief Extent used by the sliding pane.
     */
    float extent_ = -1;

    /**
     * @brief User intent is independent from selection availability.
     */
    bool expanded_;

    /**
     * @brief Whether available is active for the sliding pane.
     */
    bool available_ = true;

    /**
     * @brief One timeline on the parent and optional geometry and visibility observers.
     */
    AnimationId track_ = 0;

    /**
     * @brief Callback used by the sliding pane to handle on extent.
     */
    std::function<void(float)> on_extent_;

    /**
     * @brief Callback used by the sliding pane to handle on present.
     */
    std::function<void(bool)> on_present_;
};

}  // namespace XOS::UI

#endif  // XOS_UI_VIEW_CONTROLLER_CONTAINER_SLIDING_PANE_H
