/**
 * @file idle-queue.h
 * @brief Scheduler-owned FIFO with a concurrently claimable prefix of idle CPUs.
 */

#ifndef MINIOS_PROCESS_IDLE_QUEUE_H
#define MINIOS_PROCESS_IDLE_QUEUE_H

namespace XOS::MiniOS::Detail {

/**
 * @brief Stores one ring entry per existing CPU record, including the boot CPU.
 * @details The scheduler alone changes the head and size. Between Offer and Close,
 * donors can reserve disjoint ranges. The scheduler waits for all claimed transfers
 * to publish their receipts before advancing the head or reusing any entry.
 */
template <typename Slot>
class IdleQueue {
public:

    struct Range {
        /**
         * @brief Starting position of the reserved CPU range.
         */
        unsigned first_;

        /**
         * @brief Number of destinations granted to this donor.
         */
        unsigned count_;
    };

    void Initialize(Slot* slots, unsigned capacity) noexcept {
        slots_    = slots;
        capacity_ = capacity;
    }

    void Push(unsigned cpu) noexcept {
        slots_[Position(size_)].idle_cpu_ = cpu;
        ++size_;
    }

    [[nodiscard]] unsigned Front() const noexcept {
        return size_ ? At(0) : 0;
    }

    [[nodiscard]] unsigned At(unsigned offset) const noexcept {
        return slots_[Position(offset)].idle_cpu_;
    }

    void Pop() noexcept {
        head_ = Position(1);
        --size_;
    }

    /**
     * @brief Publishes at most one destination per transferable peer.
     */
    void Offer(unsigned peers) noexcept {
        if (peers && size_) {
            offered_ = peers < size_ ? peers : size_;
            __atomic_store_n(&available_, offered_, __ATOMIC_RELEASE);
        }
    }

    /**
     * @brief Reserves a contiguous range, leaving the caller's active thread in place.
     */
    [[nodiscard]] Range Claim(unsigned peers) noexcept {
        unsigned left = __atomic_load_n(&available_, __ATOMIC_RELAXED);
        while (left && peers) {
            const unsigned count = peers < left ? peers : left;

            /*
             * Read the ring only after winning. An old observation of 'left' can
             * match a later round, in which case the reservation belongs to it.
             */
            if (__atomic_compare_exchange_n(
                    &available_, &left, left - count, true, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
                return {offered_ - left, count};
            }
        }
        return {};
    }

    /**
     * @brief Commits only claimed CPUs. The callback acquires each donor's receipt.
     */
    template <typename Receive>
    unsigned Close(Receive receive) noexcept {
        if (!offered_) {
            return 0;
        }

        const unsigned left    = __atomic_exchange_n(&available_, 0u, __ATOMIC_ACQUIRE);
        const unsigned claimed = offered_ - left;
        for (unsigned i = 0; i < claimed; ++i) {
            receive(At(i));
        }
        head_ = Position(claimed);
        size_ -= claimed;
        offered_ = 0;
        return claimed;
    }

private:

    [[nodiscard]] unsigned Position(unsigned offset) const noexcept {
        const unsigned position = head_ + offset;
        return position < capacity_ ? position : position - capacity_;
    }

    /**
     * @brief Borrowed ring storage indexed by CPU position.
     */
    Slot* slots_{};

    /**
     * @brief Maximum number of idle CPU entries.
     */
    unsigned capacity_{};

    /**
     * @brief Ring index of the oldest idle CPU.
     */
    unsigned head_{};

    /**
     * @brief Number of CPUs retained in the FIFO.
     */
    unsigned size_{};

    /**
     * @brief Length of the prefix published to donors.
     */
    unsigned offered_{};

    /**
     * @brief Number of published CPUs not yet claimed.
     */
    unsigned available_{};
};

}  // namespace XOS::MiniOS::Detail

#endif  // MINIOS_PROCESS_IDLE_QUEUE_H
