/**
 * @file scroll-motion.h
 * @brief Holds frame-driven scroll inertia shared by scrollable containers.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_CONTAINER_SCROLL_MOTION_H
#define NXR_UI_VIEW_CONTROLLER_CONTAINER_SCROLL_MOTION_H

#include "../../../backend/pointer-event.h"

#include <chrono>
#include <optional>

namespace XOS::UI::Detail {

/**
 * @brief Accumulates wheel steps and continues eligible finger gestures after release.
 */
class ScrollMotion final {
public:

    /**
     * @brief Toggle damping and stop an active motion when disabled.
     * @param enabled True to enable wheel damping and post-release momentum.
     */
    void SetEnabled(bool enabled) noexcept;

    /**
     * @brief Read the scroll damping preference.
     * @return True when enabled.
     */
    [[nodiscard]] bool IsEnabled() const noexcept;

    /**
     * @brief Stop motion at its currently displayed position and forget finger velocity.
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
     * @return True when the step changed motion or is already covered by pending travel.
     */
    [[nodiscard]] bool Queue(
        double                                offset,
        double                                delta,
        double                                limit,
        std::chrono::steady_clock::time_point now) noexcept;

    /**
     * @brief Advance motion from the native frame time.
     * @param now Time of the frame being prepared.
     * @param limit Scroll limit for the current viewport.
     * @return Updated logical position, or no value while idle.
     */
    [[nodiscard]] std::optional<double> Advance(
        std::chrono::steady_clock::time_point now,
        double                                limit) noexcept;

    /**
     * @brief Report whether another native frame is needed.
     * @return True while moving toward a target.
     */
    [[nodiscard]] bool IsActive() const noexcept;

    /**
     * @brief Apply one scroll event or schedule the remaining distance on the display clock.
     * @param event Local scroll event with an optional device-managed gesture.
     * @param offset Current displayed scroll position in logical pixels.
     * @param limit Current upper scroll bound in logical pixels.
     * @param paced True when this viewport has a native frame clock.
     * @param now Monotonic start of any new animation segment.
     * @param viewportExtent Visible logical height used to resolve page-wheel events.
     * @return New displayed offset, or no value if the event should propagate.
     */
    [[nodiscard]] std::optional<double> Handle(
        const PointerEvent&                   event,
        double                                offset,
        double                                limit,
        bool                                  paced,
        std::chrono::steady_clock::time_point now,
        double                                viewportExtent = 0) noexcept;

private:

    /**
     * @brief Update the sampled velocity while the fingers still control the scroll position.
     * @param distance Applied distance in logical pixels after clamping to the viewport bounds.
     * @param time Device timestamp in wrapping milliseconds.
     */
    void TrackFinger(double distance, std::uint32_t time) noexcept;

    /**
     * @brief Start post-release travel with the last sampled finger velocity.
     * @param offset Current displayed scroll offset.
     * @param limit Current scroll limit.
     * @param time Device timestamp of the release in wrapping milliseconds.
     * @param now Animation start on the monotonic frame clock.
     * @return True when a damped segment began.
     */
    bool StartFling(
        double                                offset,
        double                                limit,
        std::uint32_t                         time,
        std::chrono::steady_clock::time_point now) noexcept;

    /**
     * @brief Convert elapsed time to a bounded interpolation parameter.
     * @param now Sample time in the UI clock.
     * @return Fraction of the active segment elapsed.
     * @pre A scroll segment is active.
     */
    [[nodiscard]] double GetProgress(std::chrono::steady_clock::time_point now) const noexcept;

    /**
     * @brief Sample the position of the current segment.
     * @param progress Bounded fraction of the segment elapsed.
     * @return Position in logical pixels.
     */
    [[nodiscard]] double SamplePosition(double progress) const noexcept;

    /**
     * @brief Sample the derivative of the interpolation with respect to normalized time.
     * @param progress Bounded fraction of the segment elapsed.
     * @return Signed logical pixels per segment at the sample.
     */
    [[nodiscard]] double SampleSlope(double progress) const noexcept;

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
     * @brief Initial signed velocity expressed as logical pixels per segment duration.
     */
    double initial_slope_ = 0;

    /**
     * @brief Destination after all accepted wheel steps.
     */
    double target_ = 0;

    /**
     * @brief Latest position from system momentum packets, applied together on the next draw.
     */
    std::optional<double> native_target_;

    /**
     * @brief Duration of the active wheel or post-release segment.
     */
    std::chrono::duration<double, std::milli> duration_{160};

    /**
     * @brief True when the active segment carries queued wheel travel.
     */
    bool wheel_segment_ = false;

    /**
     * @brief Most recent device timestamp from a finger that moved this viewport.
     */
    std::optional<std::uint32_t> finger_time_;

    /**
     * @brief Filtered signed finger movement in logical pixels per millisecond.
     */
    double finger_velocity_ = 0;
};

}

#endif
