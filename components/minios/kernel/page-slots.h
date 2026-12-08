/**
 * @file page-slots.h
 * @brief Constant-time allocation of indices in a fixed page pool.
 */

#ifndef MINIOS_KERNEL_PAGE_SLOTS_H
#define MINIOS_KERNEL_PAGE_SLOTS_H

#include <stddef.h>
#include <stdint.h>

namespace XOS::MiniOS::Detail {

/**
 * @brief Stack of free slots for a serialized page allocator.
 * @tparam Capacity Number of pages which callers may own simultaneously.
 */
template <size_t Capacity>
class PageSlots {
public:

    /**
     * @brief Initializes the free stack so initial allocations proceed in address order.
     */
    constexpr PageSlots() noexcept : slots_{}, free_(Capacity) {
        static_assert(Capacity > 0 && Capacity <= UINT16_MAX);
        for (size_t index = 0; index < Capacity; ++index) {
            slots_[index] = static_cast<uint16_t>(Capacity - index - 1);
        }
    }

    /**
     * @brief Claims one free slot.
     * @return Owned page index, or Capacity when the pool is full.
     */
    [[nodiscard]] size_t Claim() noexcept {
        return free_ == 0 ? Capacity : slots_[--free_];
    }

    /**
     * @brief Returns a live slot to the pool.
     * @param index Index previously returned by Claim and still owned by the caller.
     */
    void Release(size_t index) noexcept {
        slots_[free_++] = static_cast<uint16_t>(index);
    }

    /**
     * @brief Reads the number of free slots.
     * @return Number of successful claims available before exhaustion.
     */
    [[nodiscard]] size_t Free() const noexcept {
        return free_;
    }

private:

    /**
     * @brief Reusable slot indices, followed by unused positions.
     */
    uint16_t slots_[Capacity];

    /**
     * @brief Number of available indices currently on the free stack.
     */
    size_t free_;
};

}  // namespace XOS::MiniOS::Detail

#endif
