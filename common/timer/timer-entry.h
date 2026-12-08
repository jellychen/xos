/**
 * @file timer-entry.h
 * @brief Defines reusable timer slots and their queue metadata.
 */

#ifndef COMMON_TIMER_TIMER_ENTRY_H
#define COMMON_TIMER_TIMER_ENTRY_H

#include "timer.h"

#include <limits>

namespace XOS::Common::Detail {

/**
 * @brief Index into the scheduler's slot storage.
 */
using TimerIndex = std::uint32_t;

/**
 * @brief Sentinel for an empty link or an unavailable index.
 */
inline constexpr TimerIndex kNoTimer = std::numeric_limits<TimerIndex>::max();

/**
 * @brief Identifies the structure from which an active registration can be removed.
 */
enum class TimerLocation : std::uint8_t {
    /**
     * @brief Available for reuse or permanently retired after generation exhaustion.
     */
    FREE,
    /**
     * @brief Stored in the selected deadline backend.
     */
    QUEUED,
    /**
     * @brief An interval whose callback is executing outside the scheduler lock.
     */
    RUNNING,
};

/**
 * @brief Holds hot scheduling metadata separately from owned callback storage.
 */
struct TimerEntry {
    /**
     * @brief Deadline in milliseconds and queue insertion order for equal deadlines.
     */
    std::uint64_t deadline_ = 0;

    /**
     * @brief Submission order used to break ties between equal deadlines.
     */
    std::uint64_t order_ = 0;

    /**
     * @brief Repeat interval in milliseconds. Zero identifies a one-shot timer.
     */
    std::uint64_t interval_ = 0;

    /**
     * @brief Slot generation identifying the current registration.
     */
    std::uint32_t generation_ = 0;

    /**
     * @brief Previous list entry or heap position, and next list entry or free slot.
     */
    TimerIndex previous_ = kNoTimer;

    /**
     * @brief Index of the next entry in the current intrusive list.
     */
    TimerIndex next_ = kNoTimer;

    /**
     * @brief Wheel bucket index and the entry's current queue membership.
     */
    std::uint16_t bucket_ = 0;

    /**
     * @brief Identifies which scheduler structure currently owns the entry.
     */
    TimerLocation location_ = TimerLocation::FREE;
};

}  // namespace XOS::Common::Detail

#endif  // COMMON_TIMER_TIMER_ENTRY_H
