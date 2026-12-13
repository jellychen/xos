/**
 * @file task-table.h
 * @brief Stable scheduler slots with an inline prefix and paged overflow.
 */

#ifndef MINIOS_PROCESS_TASK_TABLE_H
#define MINIOS_PROCESS_TASK_TABLE_H

#include "arch/arm64/mmu.h"
#include "arch/arm64/physical-pages.h"
#include "kernel/placement.h"
#include "process/task-index-block.h"
#include "process/task-iterator.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Keeps task addresses and indices stable across growth and tail reclamation.
 * @details Only the scheduler mutates this table. Each thread slot also supplies one
 * heap position independent of the thread's lifetime, so parking cannot fail.
 */
template <typename Task, unsigned Inline, unsigned Limit>
class TaskTable {
    /**
     * @brief Pairs a stable slot with an independent timer heap position.
     */
    struct Entry {
        /**
         * @brief Task backed by a physical page run.
         */
        Task* task_;

        /**
         * @brief Borrowed timer heap element, possibly for another slot.
         */
        Task* timer_;
    };

    /**
     * @brief Number of slot references fitting on one index page.
     */
    static constexpr unsigned entries_per_block_ = kUserPage / sizeof(Entry);

    /**
     * @brief Physical pages required by one overflow task.
     */
    static constexpr unsigned pages_per_task_ = (sizeof(Task) + kUserPage - 1) / kUserPage;

    using Block = TaskIndexBlock<Entry, entries_per_block_>;

    static_assert(Inline <= Limit && sizeof(Block) <= kUserPage && alignof(Task) <= kUserPage);

public:

    using Iterator = TaskIterator<TaskTable, Task>;

    /**
     * @brief Starts traversal at the inline prefix.
     * @return First slot or the end cursor for an empty table.
     */
    Iterator begin() noexcept {
        return {*this, 0};
    }

    /**
     * @brief Bounds traversal to published slots.
     * @return Cursor immediately past the last task.
     */
    Iterator end() noexcept {
        return {*this, size_};
    }

    /**
     * @brief Counts published slots including reusable records.
     * @return Current traversal length.
     */
    unsigned Size() const noexcept {
        return size_;
    }

    /**
     * @brief Accesses inline and overflow slots by stable index.
     * @param index Published slot below Size().
     * @return Borrowed task until the slot is trimmed.
     */
    Task& operator[](unsigned index) noexcept {
        return index < Inline ? local_[index] : *Overflow(index).task_;
    }

    /**
     * @brief Accesses the timer heap independently of task ownership.
     * @param index Heap position below Size().
     * @return Mutable reference to a nullable task pointer.
     */
    Task*& Timer(unsigned index) noexcept {
        return index < Inline ? timers_[index] : Overflow(index).timer_;
    }

    /**
     * @brief Publishes a slot only after both storage allocations succeed.
     * @return New slot or nullptr on capacity or allocation failure.
     */
    [[nodiscard]] Task* Grow() noexcept {
        if (size_ == Limit) {
            return nullptr;
        }
        if (size_ < Inline) {
            return &local_[size_++];
        }

        const unsigned offset = size_ - Inline;
        Block*&        block  = blocks_[offset / entries_per_block_];
        const bool     fresh  = !block;
        if (fresh) {
            const uintptr_t page = ClaimPhysicalPage();
            if (!page) {
                return nullptr;
            }
            block = new (reinterpret_cast<void*>(page)) Block{};
        }

        const uintptr_t base = ClaimPhysicalRun(pages_per_task_);
        if (!base) {
            if (fresh) {
                ReleasePhysicalPage(reinterpret_cast<uintptr_t>(block));
                block = nullptr;
            }
            return nullptr;
        }

        Task* task = new (reinterpret_cast<void*>(base)) Task{};
        block->entries_[offset % entries_per_block_].task_ = task;
        ++size_;
        return task;
    }

    /**
     * @brief Drops free suffix records and any index pages no longer in use.
     * @param unused Predicate identifying reclaimable tasks.
     */
    template <typename Unused>
    void Trim(Unused unused) noexcept {
        while (size_ > Inline && unused((*this)[size_ - 1])) {
            const unsigned  offset = --size_ - Inline;
            Block*&         block  = blocks_[offset / entries_per_block_];
            Entry&          entry  = block->entries_[offset % entries_per_block_];
            const uintptr_t base   = reinterpret_cast<uintptr_t>(entry.task_);
            entry                  = {};
            ReleasePhysicalRun(base, pages_per_task_);
            if (offset % entries_per_block_ == 0) {
                ReleasePhysicalPage(reinterpret_cast<uintptr_t>(block));
                block = nullptr;
            }
        }
    }

private:

    /**
     * @brief Locates the slot within its allocated index page.
     * @param index Published index outside the inline prefix.
     * @return Borrowed entry valid until tail reclamation.
     */
    Entry& Overflow(unsigned index) noexcept {
        const unsigned offset = index - Inline;
        return blocks_[offset / entries_per_block_]->entries_[offset % entries_per_block_];
    }

    /**
     * @brief Inline prefix requiring no page allocation.
     */
    Task local_[Inline];

    /**
     * @brief Timer heap prefix for small workloads.
     */
    Task* timers_[Inline];

    /**
     * @brief Index pages allocated as the overflow region grows.
     */
    Block* blocks_[(Limit - Inline + entries_per_block_ - 1) / entries_per_block_];

    /**
     * @brief Number of fully initialized slots.
     */
    unsigned size_;
};

}  // namespace XOS::MiniOS::Detail

#endif  // MINIOS_PROCESS_TASK_TABLE_H
