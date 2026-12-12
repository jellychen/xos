/**
 * @file timer-heap.h
 * @brief Declares an indexed four-way min-heap backed by the existing timer pages.
 */

#ifndef COMMON_TIMER_TIMER_HEAP_H
#define COMMON_TIMER_TIMER_HEAP_H

#include "timer-storage.h"

#include <optional>

namespace XOS::Common::Detail {

/**
 * @brief Compares adjacent heap keys and tracks a reverse position for every live handle.
 * @details Each acquired slot also reserves one heap position. A position stores its key
 *          and the corresponding slot index independently of that slot's lifecycle data.
 */
class TimerHeap final {
public:

    /**
     * @brief Bind the heap to the scheduler's pages.
     * @param storage Slot storage that outlives the heap.
     */
    explicit TimerHeap(const TimerStorage& storage) noexcept;

    /**
     * @brief Insert a new deadline in an already allocated position.
     * @param index Detached slot to enqueue.
     * @param deadline Absolute deadline in milliseconds.
     * @param order Insertion order for resolving equal deadlines.
     */
    void Add(TimerIndex index, std::uint64_t deadline, std::uint64_t order) noexcept;

    /**
     * @brief Remove a slot using its reverse position.
     * @param index Slot queued in this heap.
     */
    void Remove(TimerIndex index) noexcept;

    /**
     * @brief Read the earliest deadline without removing the entry.
     * @return Absolute deadline in milliseconds, or std::nullopt when empty.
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
     * @brief Ordering data carried across positions while restoring heap order.
     */
    struct Node {
        /**
         * @brief Absolute millisecond deadline.
         */
        std::uint64_t deadline_;

        /**
         * @brief Enqueue order among equal deadlines.
         */
        std::uint64_t order_;

        /**
         * @brief Stable handle slot for the callback.
         */
        TimerIndex index_;

        /**
         * @brief Compare a pair of nodes in dispatch order.
         * @param other Node to compare with.
         * @return True when this node precedes the other.
         */
        [[nodiscard]] bool operator<(const Node& other) const noexcept {
            if (deadline_ != other.deadline_) {
                return deadline_ < other.deadline_;
            }
            return order_ < other.order_;
        }
    };

    /**
     * @brief Read a heap position without following the slot index.
     * @param position Occupied position in the dense heap.
     * @return Ordering key and the corresponding slot index.
     */
    [[nodiscard]] Node Read(TimerIndex position) const noexcept;

    /**
     * @brief Write a heap position and its reverse index.
     * @param position Destination position.
     * @param node Node to place.
     */
    void Place(TimerIndex position, const Node& node) noexcept;

    /**
     * @brief Fill a gap by moving later parents down.
     * @param position Open heap position.
     * @param node Node to place.
     */
    void SiftUp(TimerIndex position, const Node& node) noexcept;

    /**
     * @brief Fill a gap by moving earlier children up.
     * @param position Open heap position.
     * @param node Node to place.
     */
    void SiftDown(TimerIndex position, const Node& node) noexcept;

    /**
     * @brief Branching factor that groups four consecutive keys for each comparison.
     */
    static constexpr TimerIndex arity_ = 4;

    /**
     * @brief Borrowed storage for both positions and slots.
     */
    const TimerStorage& storage_;

    /**
     * @brief Number of occupied positions.
     */
    TimerIndex size_ = 0;
};

}  // namespace XOS::Common::Detail

#endif  // COMMON_TIMER_TIMER_HEAP_H
