/**
 * @file deadline.h
 * @brief Represents a monotonic deadline with saturating time arithmetic.
 */

#ifndef COMMON_TIME_DEADLINE_H
#define COMMON_TIME_DEADLINE_H

#include <chrono>

namespace XOS::Common {

/**
 * @brief An immutable time limit measured by the steady clock.
 * @details Pass an explicit clock sample to calculate timeouts deterministically.
 */
class Deadline final {
public:

    /**
     * @brief Monotonic clock used for time points and durations.
     */
    using Clock = std::chrono::steady_clock;

    /**
     * @brief Absolute instant on the monotonic clock.
     */
    using TimePoint = Clock::time_point;

    /**
     * @brief Relative time in native steady-clock ticks.
     */
    using Duration = Clock::duration;

    /**
     * @brief Wrap an absolute steady-clock instant.
     * @param due Instant at which the deadline expires.
     */
    explicit constexpr Deadline(TimePoint due) noexcept : due_(due) {
    }

    /**
     * @brief Calculate a time limit relative to a clock sample.
     * @param delay Positive timeout in native clock ticks. Nonpositive values expire immediately.
     * @param now Clock sample from which to compute the limit.
     * @return Deadline capped at the latest representable time point.
     */
    [[nodiscard]] static constexpr Deadline After(
        Duration  delay,
        TimePoint now = Clock::now()) noexcept {
        if (delay <= Duration::zero()) {
            return Deadline(now);
        }
        // Shift the upper bound by the positive timeout before adding to the clock sample.
        constexpr auto latest = (TimePoint::max)();
        return Deadline(now > latest - delay ? latest : now + delay);
    }

    /**
     * @brief Access the time point for use in timed waits.
     * @return Absolute steady-clock deadline.
     */
    [[nodiscard]] constexpr TimePoint GetTimePoint() const noexcept {
        return due_;
    }

    /**
     * @brief Check whether the deadline has arrived.
     * @param now Clock sample to compare with the deadline.
     * @return True at or after the deadline.
     */
    [[nodiscard]] constexpr bool IsExpired(TimePoint now = Clock::now()) const noexcept {
        return now >= due_;
    }

    /**
     * @brief Calculate how long remains until the deadline.
     * @param now Clock sample from which to measure the interval.
     * @return Nonnegative duration capped at the largest representable interval.
     */
    [[nodiscard]] constexpr Duration Remaining(TimePoint now = Clock::now()) const noexcept {
        if (IsExpired(now)) {
            return Duration::zero();
        }
        // Only samples before the clock epoch can make a positive difference overflow.
        if (now < TimePoint{} && due_ > (TimePoint::max)() + now.time_since_epoch()) {
            return (Duration::max)();
        }
        return due_ - now;
    }

private:

    /**
     * @brief Absolute instant when remaining time reaches zero.
     */
    TimePoint due_;
};

}  // namespace XOS::Common

#endif  // COMMON_TIME_DEADLINE_H
