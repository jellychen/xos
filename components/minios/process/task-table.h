/**
 * @file task-table.h
 * @brief Stable scheduler slots with an inline prefix and paged overflow.
 */

#ifndef MINIOS_PROCESS_TASK_TABLE_H
#define MINIOS_PROCESS_TASK_TABLE_H

#include "arch/arm64/mmu.h"
#include "arch/arm64/physical-pages.h"
#include "kernel/placement.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Keeps task addresses and indices stable across growth and tail reclamation.
 * @details Only the scheduler mutates this table. Each thread slot also supplies one
 * heap position independent of the thread's lifetime, so parking cannot fail.
 */
template <typename Task, unsigned Inline, unsigned Limit>
class TaskTable {
    struct Entry {
        Task* task_;
        Task* timer_;
    };

    static constexpr unsigned kEntries = kUserPage / sizeof(Entry);
    static constexpr unsigned kPages   = (sizeof(Task) + kUserPage - 1) / kUserPage;

    struct Block {
        Entry entries_[kEntries];
    };

    static_assert(Inline <= Limit && sizeof(Block) <= kUserPage && alignof(Task) <= kUserPage);

public:

    /** @brief Iterates the exposed prefix without assuming contiguous records. */
    class Iterator {
    public:

        Iterator(TaskTable& table, unsigned index) noexcept : table_(table), index_(index) {
        }

        Task& operator*() const noexcept {
            return table_[index_];
        }

        Iterator& operator++() noexcept {
            ++index_;
            return *this;
        }

        bool operator!=(const Iterator& other) const noexcept {
            return index_ != other.index_;
        }

    private:

        TaskTable& table_;
        unsigned   index_;
    };

    Iterator begin() noexcept {
        return {*this, 0};
    }

    Iterator end() noexcept {
        return {*this, size_};
    }

    unsigned Size() const noexcept {
        return size_;
    }

    Task& operator[](unsigned index) noexcept {
        return index < Inline ? local_[index] : *Overflow(index).task_;
    }

    Task*& Timer(unsigned index) noexcept {
        return index < Inline ? timers_[index] : Overflow(index).timer_;
    }

    /** @brief Publishes a slot only after both storage allocations succeed. */
    [[nodiscard]] Task* Grow() noexcept {
        if (size_ == Limit) {
            return nullptr;
        }
        if (size_ < Inline) {
            return &local_[size_++];
        }
        const unsigned offset = size_ - Inline;
        Block*&        block  = blocks_[offset / kEntries];
        const bool     fresh  = !block;
        if (fresh) {
            const uintptr_t page = ClaimPhysicalPage();
            if (!page) {
                return nullptr;
            }
            block = new (reinterpret_cast<void*>(page)) Block{};
        }
        const uintptr_t base = ClaimPhysicalRun(kPages);
        if (!base) {
            if (fresh) {
                ReleasePhysicalPage(reinterpret_cast<uintptr_t>(block));
                block = nullptr;
            }
            return nullptr;
        }
        Task* task                               = new (reinterpret_cast<void*>(base)) Task{};
        block->entries_[offset % kEntries].task_ = task;
        ++size_;
        return task;
    }

    /** @brief Drops free suffix records and any index pages no longer in use. */
    template <typename Unused>
    void Trim(Unused unused) noexcept {
        while (size_ > Inline && unused((*this)[size_ - 1])) {
            const unsigned  offset = --size_ - Inline;
            Block*&         block  = blocks_[offset / kEntries];
            Entry&          entry  = block->entries_[offset % kEntries];
            const uintptr_t base   = reinterpret_cast<uintptr_t>(entry.task_);
            entry                  = {};
            ReleasePhysicalRun(base, kPages);
            if (offset % kEntries == 0) {
                ReleasePhysicalPage(reinterpret_cast<uintptr_t>(block));
                block = nullptr;
            }
        }
    }

private:

    Entry& Overflow(unsigned index) noexcept {
        const unsigned offset = index - Inline;
        return blocks_[offset / kEntries]->entries_[offset % kEntries];
    }

    Task     local_[Inline];
    Task*    timers_[Inline];
    Block*   blocks_[(Limit - Inline + kEntries - 1) / kEntries];
    unsigned size_;
};

}  // namespace XOS::MiniOS::Detail

#endif  // MINIOS_PROCESS_TASK_TABLE_H
