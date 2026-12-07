/**
 * @file scroll-motion.h
 * @brief Holds the damped wheel motion shared by scrollable containers.
 */

#ifndef NXR_UI_VIEW_SCROLL_MOTION_H
#define NXR_UI_VIEW_SCROLL_MOTION_H

#include <chrono>
#include <optional>

namespace XOS::UI::Detail {

/**
 * @brief Accumulates wheel steps and decelerates toward the requested position.
 */
class ScrollMotion final {
public:

    /**
     * @brief Toggle damping and stop an active motion when disabled.
     * @param enabled True to animate discrete wheel input.
     */
    void SetEnabled(bool enabled) noexcept;

    /**
     * @brief Read the scroll damping preference.
     * @return True when enabled.
     */
    [[nodiscard]] bool IsEnabled() const noexcept;

    /**
     * @brief Stop a wheel animation at its currently displayed position.
     */
    void Cancel() noexcept;

    /**
     * @brief Shift the active animation when the list's anchor changes coordinate.
     * @param delta Change to the anchor offset in logical pixels.
     */
    void Translate(double delta) noexcept;

    /**
     * @brief Queue a finite wheel step within the scroll range.
     * @param offset Current displayed logical position.
     * @param delta Wheel distance in logical pixels.
     * @param limit Maximum scroll offset.
     * @param now Time of the current input event.
     * @return True when the step changed the destination.
     */
    [[nodiscard]] bool Queue(
        double offset, double delta, double limit, std::chrono::steady_clock::time_point now) noexcept;

    /**
     * @brief Advance motion from the native frame time.
     * @param now Time of the frame being prepared.
     * @param limit Scroll limit for the current viewport.
     * @return Updated logical position, or no value while idle.
     */
    [[nodiscard]] std::optional<double> Advance(
        std::chrono::steady_clock::time_point now, double limit) noexcept;

    /**
     * @brief Report whether another native frame is needed.
     * @return True while moving toward a target.
     */
    [[nodiscard]] bool IsActive() const noexcept;

private:

    /**
     * @brief Whether damped wheel input and native momentum are enabled.
     */
    bool enabled_ = true;

    /**
     * @brief Start of the current damping segment, cleared while idle.
     */
    std::optional<std::chrono::steady_clock::time_point> start_;

    /**
     * @brief Displayed offset when the current segment started.
     */
    double origin_ = 0;

    /**
     * @brief Destination after all accepted wheel steps.
     */
    double target_ = 0;
};

}

#endif
