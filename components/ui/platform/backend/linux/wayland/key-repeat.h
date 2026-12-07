/**
 * @file key-repeat.h
 * @brief Tracks the compositor-configured deadline for a held Wayland key.
 */

#ifndef NXR_UI_PLATFORM_BACKEND_LINUX_WAYLAND_KEY_REPEAT_H
#define NXR_UI_PLATFORM_BACKEND_LINUX_WAYLAND_KEY_REPEAT_H

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <optional>

namespace XOS::UI::Detail {

/**
 * @brief Repeats the latest eligible key within the focus session which received its press.
 */
class WaylandKeyRepeat final {
public:

    /**
     * @brief Monotonic clock also used for the Wayland connection's event waits.
     */
    using Clock = std::chrono::steady_clock;

    /**
     * @brief Apply compositor preferences to the current and future held keys.
     * @param rate Repeats per second, with zero disabling client-side repeats.
     * @param delay Initial delay in milliseconds.
     * @param now Monotonic receipt time of the preferences.
     */
    void Configure(std::int32_t rate, std::int32_t delay, Clock::time_point now) noexcept {
        if (rate <= 0) {
            period_ = {};
            Cancel();
            return;
        }
        const auto interval = std::chrono::nanoseconds(std::chrono::seconds(1)) / rate;
        period_             = std::chrono::ceil<Clock::duration>(
            std::max(interval, std::chrono::nanoseconds(std::chrono::milliseconds(1))));
        delay_ = std::chrono::ceil<Clock::duration>(std::chrono::milliseconds(std::max(delay, 0)));
        if (key_) {
            due_ = now + (repeating_ ? period_ : delay_);
        }
    }

    /**
     * @brief Arm the repeat schedule for a repeatable XKB key.
     * @param key Wayland evdev code of the physical key.
     * @param focus Focus session that owns the press.
     * @param now Monotonic receipt time of the press.
     */
    void Press(std::uint32_t key, std::uint64_t focus, Clock::time_point now) noexcept {
        if (period_ > Clock::duration::zero()) {
            key_           = key;
            focus_session_ = focus;
            due_           = now + delay_;
            repeating_     = false;
        }
    }

    /**
     * @brief Stop a held key when the compositor reports that it was released.
     * @param key Wayland evdev code of the released key.
     */
    void Release(std::uint32_t key) noexcept {
        if (key_ == key) {
            Cancel();
        }
    }

    /**
     * @brief Discard any held key on native focus, keyboard or keymap changes.
     */
    void Cancel() noexcept {
        key_.reset();
    }

    /**
     * @brief Get the next wakeup for the native connection.
     * @return Due time, or empty while no eligible key is held.
     */
    [[nodiscard]] std::optional<Clock::time_point> GetDeadline() const noexcept {
        return key_ ? std::optional(due_) : std::nullopt;
    }

    /**
     * @brief Take one scheduled repeat, skipping missed periods after a delayed dispatch.
     * @param now Current monotonic time.
     * @param focus Currently focused view session.
     * @return Evdev key code when due and still in its original focus session.
     */
    [[nodiscard]] std::optional<std::uint32_t> Take(
        Clock::time_point now,
        std::uint64_t     focus) noexcept {
        if (!key_) {
            return {};
        }
        if (focus != focus_session_) {
            Cancel();
            return {};
        }
        if (now < due_) {
            return {};
        }
        repeating_ = true;
        due_ += (1 + (now - due_) / period_) * period_;
        return key_;
    }

private:

    /**
     * @brief Most recently pressed repeatable evdev key that is still held.
     */
    std::optional<std::uint32_t> key_;

    /**
     * @brief Focus session associated with the original physical key press.
     */
    std::uint64_t focus_session_ = 0;

    /**
     * @brief Delay before emitting the first repeat.
     */
    Clock::duration delay_{};

    /**
     * @brief Time between repeats, or zero while they are disabled by the compositor.
     */
    Clock::duration period_{};

    /**
     * @brief Earliest time when the next repeat can be dispatched.
     */
    Clock::time_point due_{};

    /**
     * @brief Whether the held key is past its first scheduled repeat.
     */
    bool repeating_ = false;
};

}

#endif
