/**
 * @file timer-heap.h
 * @brief Declares an indexed binary min-heap for pending timers.
 */

#ifndef COMMON_TIMER_TIMER_HEAP_H
#define COMMON_TIMER_TIMER_HEAP_H

#include "timer-storage.h"

#include <deque>
#include <optional>

namespace XOS::Common::Detail {

/**
 * @brief Tracks slots in deadline order with direct removal by slot index.
 */
class TimerHeap final {
public:

    /**
     * @brief Bind the heap to its stable slot storage.
     * @param storage Slot storage that outlives the heap.
     */
    explicit TimerHeap(const TimerStorage& storage);

    /**
     * @brief Reserve a position for a new registration, including its future interval rearms.
     * @param count Registrations that can need a heap position at the same time.
     * @throws std::bad_alloc If the segmented heap cannot grow.
     */
    void Reserve(std::size_t count);

    /**
     * @brief Queue a detached slot using a reserved position.
     * @param index Slot to queue.
     */
    void Add(TimerIndex index) noexcept;

    /**
     * @brief Remove a slot using its recorded heap position.
     * @param index Slot queued in this heap.
     */
    void Remove(TimerIndex index) noexcept;

    /**
     * @brief Read the next deadline without removing an entry.
     * @return Earliest absolute deadline in milliseconds, or std::nullopt when empty.
     */
    [[nodiscard]] std::optional<std::uint64_t> NextDeadline() const noexcept;

    /**
     * @brief Extract the earliest eligible slot.
     * @param now Latest eligible millisecond deadline.
     * @param cutoff Last eligible queue insertion order.
     * @return Slot index, or kNoTimer if none is due in this tick.
     */
    [[nodiscard]] TimerIndex Take(std::uint64_t now, std::uint64_t cutoff) noexcept;

private:

    /**
     * @brief Fill a position by moving earlier entries down until the new slot fits.
     * @param position Heap position available for placement.
     * @param index Timer slot to place.
     */
    void SiftUp(TimerIndex position, TimerIndex index) noexcept;

    /**
     * @brief Fill a position by moving earlier children up until the new slot fits.
     * @param position Heap position available for placement.
     * @param index Timer slot to place.
     */
    void SiftDown(TimerIndex position, TimerIndex index) noexcept;

    /**
     * @brief Borrowed slots, reserved positions, and the number of occupied positions.
     */
    const TimerStorage& storage_;

    /**
     * @brief Indexed storage for heap entries, with positions mirrored in timer metadata.
     */
    std::deque<TimerIndex> entries_;

    /**
     * @brief Number of live heap entries.
     */
    TimerIndex size_ = 0;
};

}  // namespace XOS::Common::Detail

#endif  // COMMON_TIMER_TIMER_HEAP_H
