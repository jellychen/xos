/**
 * @file timer-handle.h
 * @brief Defines the opaque identity of an individual timer registration.
 */

#ifndef COMMON_TIMER_TIMER_HANDLE_H
#define COMMON_TIMER_TIMER_HANDLE_H

#include <cstdint>

namespace XOS::Common {
namespace Detail {
struct TimerState;
}

/**
 * @brief Identifies a slot generation in its originating queue.
 */
class TimerHandle final {
public:

    /**
     * @brief Create an empty handle.
     */
    TimerHandle() noexcept = default;

    /**
     * @brief Check whether a handle identifies a registration.
     * @return True for a nonempty handle. Use Timer::IsValid to check whether it is active.
     */
    explicit operator bool() const noexcept {
        return queue_ != 0;
    }

    /**
     * @brief Compare registration identities.
     * @param other Handle to compare.
     * @return True for the same registration, or when both handles are empty.
     */
    bool operator==(const TimerHandle& other) const noexcept = default;

private:

    friend struct Detail::TimerState;

    /**
     * @brief Create a handle for an active registration.
     * @param queue Identity of the owning queue.
     * @param index Slot index in that queue.
     * @param generation Slot generation of the registration.
     */
    TimerHandle(std::uint64_t queue, std::uint32_t index, std::uint32_t generation) noexcept
        : queue_(queue), index_(index), generation_(generation) {
    }

    /**
     * @brief Originating queue, slot index and slot generation.
     */
    std::uint64_t queue_ = 0;

    /**
     * @brief Slot index in the owning timer queue.
     */
    std::uint32_t index_ = 0;

    /**
     * @brief Slot generation used to reject handles after reuse.
     */
    std::uint32_t generation_ = 0;
};

}  // namespace XOS::Common

#endif  // COMMON_TIMER_TIMER_HANDLE_H
