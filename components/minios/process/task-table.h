/**
 * @file task-table.h
 * @brief A stable task array sized at boot and initialized as the scheduler uses it.
 */

#ifndef MINIOS_PROCESS_TASK_TABLE_H
#define MINIOS_PROCESS_TASK_TABLE_H

#include "kernel/placement.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Exposes occupied or previously used slots from stable boot-time storage.
 * @tparam Task Trivial process or thread record whose zero state is available.
 */
template <typename Task>
class TaskTable {
public:

    /**
     * @brief Uses the small fallback or a memory-sized allocation for stable slot addresses.
     * @param fallback Zero-initialized fallback array.
     * @param fallbackCount Number of elements in the fallback array.
     * @param storage Optional aligned boot allocation.
     * @param count Capacity of the boot allocation.
     */
    void
    Initialize(Task* fallback, unsigned fallbackCount, void* storage, unsigned count) noexcept {
        slots_    = storage != nullptr ? new (storage) Task[count] : fallback;
        capacity_ = storage != nullptr ? count : fallbackCount;
    }

    /**
     * @brief Publishes one more initialized slot unless the backing array is full.
     * @return New available slot, or null when capacity is exhausted.
     */
    [[nodiscard]] Task* Grow() noexcept {
        if (size_ == capacity_) {
            return nullptr;
        }
        Task* slot = slots_ + size_++;
        __builtin_memset(slot, 0, sizeof(Task));
        return slot;
    }

    /**
     * @brief Returns the first exposed slot for traversal.
     * @return Contiguous array start.
     */
    [[nodiscard]] Task* begin() noexcept {
        return slots_;
    }

    /**
     * @brief Returns the end of the exposed portion of the array.
     * @return One-past-the-end pointer.
     */
    [[nodiscard]] Task* end() noexcept {
        return slots_ + size_;
    }

    /**
     * @brief Gets a slot by its stable index.
     * @param index Existing exposed index.
     * @return Writable task slot.
     */
    [[nodiscard]] Task& operator[](unsigned index) noexcept {
        return slots_[index];
    }

    /**
     * @brief Reports how many slots have been exposed for reuse.
     * @return Number of occupied or previously occupied slots.
     */
    [[nodiscard]] unsigned Size() const noexcept {
        return size_;
    }

private:

    /**
     * @brief Stable storage, reserved capacity, and exposed prefix size.
     */
    Task*    slots_;
    unsigned capacity_;
    unsigned size_;
};

}  // namespace XOS::MiniOS::Detail

#endif
