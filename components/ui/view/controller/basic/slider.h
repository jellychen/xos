/**
 * @file slider.h
 * @brief Declares an interactive normalized value slider.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_BASIC_SLIDER_H
#define NXR_UI_VIEW_CONTROLLER_BASIC_SLIDER_H

#include "progress-bar.h"

namespace XOS::UI {

/**
 * @brief Allows mouse dragging to select a continuous progress value.
 */
class Slider final : public ProgressBar {
public:

    /**
     * @brief Register a callback for value changes caused by dragging.
     * @param callback Listener receiving the normalized value, or empty to clear.
     */
    void SetOnValueChanged(std::function<void(float)> callback);

private:

    /**
     * @brief Draw the progress track and overlaid slider thumb.
     * @param canvas Borrowed local canvas.
     * @param bounds Logical slider bounds.
     */
    void OnDraw(SkCanvas& canvas, const SkRect& bounds) override;

    /**
     * @brief Capture a drag and update the value from the pointer coordinate.
     * @param event Element-local input.
     * @return True while handling the drag.
     */
    bool OnPointer(const PointerEvent& event) override;

    /**
     * @brief Shared callback retained while reporting a new value.
     */
    std::shared_ptr<std::function<void(float)>> changed_;

    /**
     * @brief True while the current pointer drag is active.
     */
    bool dragging_ = false;
};

}

#endif
