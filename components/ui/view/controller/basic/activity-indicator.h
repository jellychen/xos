/**
 * @file activity-indicator.h
 * @brief Defines an indeterminate Skia activity indicator.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_BASIC_ACTIVITY_INDICATOR_H
#define NXR_UI_VIEW_CONTROLLER_BASIC_ACTIVITY_INDICATOR_H

#include "../../base/element.h"

namespace XOS::UI {

/**
 * @brief Spins on native display frames while its activity flag is set.
 */
class ActivityIndicator final : public Element {
public:

    /**
     * @brief Apply running, color and inherited component properties.
     * @param name Property name.
     * @param value Property value.
     * @return True when accepted.
     */
    bool SetAttribute(std::string_view name, std::string_view value) override;

    /**
     * @brief Start or stop the indeterminate animation.
     * @param running True to continue receiving native frames.
     */
    void SetRunning(bool running);

    /**
     * @brief Read the activity state independently of the system's motion preference.
     * @return True while the activity indicator is active.
     */
    [[nodiscard]] bool IsRunning() const noexcept;

private:

    /**
     * @brief Release pending animation state when the host stops advancing frames.
     */
    void OnAnimationsStopped() noexcept override {
        if (running_) {
            running_ = false;
            start_.reset();
            SetFrameUpdatesEnabled(false);
        }
    }

    /**
     * @brief Compute the next native-clock animation angle.
     * @param time UI frame timestamp.
     * @return True to continue requesting frames.
     */
    bool OnFrame(Window::Clock::time_point time) override;

    /**
     * @brief Provide the default logical icon size.
     * @return Square logical width and height.
     */
    [[nodiscard]] SkSize MeasureContent() const noexcept override;

    /**
     * @brief Draw the current animated arc.
     * @param canvas Borrowed Skia canvas.
     * @param bounds Element-local bounds.
     */
    void OnDraw(SkCanvas& canvas, const SkRect& bounds) override;

    /**
     * @brief Animation start time, initialized by the first visible frame.
     */
    std::optional<Window::Clock::time_point> start_;

    /**
     * @brief Current arc origin in degrees.
     */
    float angle_ = 0;

    /**
     * @brief Themeable activity indicator color.
     */
    SkColor color_ = SkColorSetRGB(43, 101, 214);

    /**
     * @brief True while native frame ticks should advance the spinner.
     */
    bool running_ = true;
};

}

#endif
