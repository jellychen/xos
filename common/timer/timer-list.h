/**
 * @file timer-list.h
 * @brief Implements allocation-free lists over timer slots.
 */

#ifndef COMMON_TIMER_TIMER_LIST_H
#define COMMON_TIMER_TIMER_LIST_H

#include "timer-storage.h"

namespace XOS::Common::Detail {

/**
 * @brief Links borrowed slots for a timing wheel bucket.
 */
class TimerList final {
public:

    /**
     * @brief Append an entry using the links already present in its slot.
     * @param storage Owner of the linked slots.
     * @param index Detached slot to append.
     */
    void Push(const TimerStorage& storage, TimerIndex index) noexcept {
        auto& entry     = storage[index];
        entry.previous_ = tail_;
        entry.next_     = kNoTimer;
        if (tail_ == kNoTimer) {
            head_ = index;
        } else {
            storage[tail_].next_ = index;
        }
        tail_ = index;
    }

    /**
     * @brief Unlink an entry from any position in constant time.
     * @param storage Owner of the linked slots.
     * @param index Slot currently in this list.
     */
    void Remove(const TimerStorage& storage, TimerIndex index) noexcept {
        const auto& entry = storage[index];
        if (entry.previous_ == kNoTimer) {
            head_ = entry.next_;
        } else {
            storage[entry.previous_].next_ = entry.next_;
        }
        if (entry.next_ == kNoTimer) {
            tail_ = entry.previous_;
        } else {
            storage[entry.next_].previous_ = entry.previous_;
        }
    }

    /**
     * @brief Access the first entry.
     * @return First slot index, or kNoTimer when empty.
     */
    [[nodiscard]] TimerIndex Front() const noexcept {
        return head_;
    }

private:

    /**
     * @brief First and last slot indexes, or kNoTimer for an empty list.
     */
    TimerIndex head_ = kNoTimer;

    /**
     * @brief Index of the last entry, or the empty-list sentinel.
     */
    TimerIndex tail_ = kNoTimer;
};

}  // namespace XOS::Common::Detail

#endif  // COMMON_TIMER_TIMER_LIST_H
