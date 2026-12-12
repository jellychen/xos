/**
 * @file timer-entry.h
 * @brief Defines reusable timer slots and their queue metadata.
 */

#ifndef COMMON_TIMER_TIMER_ENTRY_H
#define COMMON_TIMER_TIMER_ENTRY_H

#include <cstdint>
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
 * @brief Holds hot scheduling data in 32 bytes on common 32-bit and 64-bit targets.
 * @details The wheel indexes all fields by slot. The heap indexes deadline, order and next_
 *          by heap position. The remaining fields always belong to the stable handle slot.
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
     * @brief Slot generation identifying the current registration.
     */
    std::uint32_t generation_ = 0;

    /**
     * @brief Previous wheel entry, heap position, or next free slot.
     */
    TimerIndex previous_ = kNoTimer;

    /**
     * @brief Next wheel entry or the slot occupying this heap position.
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
