/**
 * @file timer-storage.h
 * @brief Defines chunked storage for reusable timer slots.
 */

#ifndef COMMON_TIMER_TIMER_STORAGE_H
#define COMMON_TIMER_TIMER_STORAGE_H

#include "timer-callback.h"
#include "timer-entry.h"

#include <array>
#include <memory>
#include <utility>
#include <vector>

namespace XOS::Common::Detail {

/**
 * @brief Owns timer slots in fixed-size pages so registration never moves other callbacks.
 */
class TimerStorage final {
public:

    /**
     * @brief Acquire a fresh generation of a slot from the free list or a page.
     * @return Available index or kNoTimer when the index range is exhausted.
     * @throws std::bad_alloc If an additional page cannot be allocated.
     */
    [[nodiscard]] TimerIndex Acquire() {
        // Prefer recycled slots to keep the page count proportional to peak occupancy.
        if (free_ != kNoTimer) {
            const auto index = free_;
            auto&      entry = (*this)[index];
            free_            = entry.previous_;
            ++entry.generation_;
            return index;
        }
        if (next_ == kNoTimer) {
            return kNoTimer;
        }
        if (next_ % page_size_ == 0) {
            pages_.push_back(std::make_unique<Page>());
        }

        const auto index           = next_++;
        (*this)[index].generation_ = 1;
        return index;
    }

    /**
     * @brief Return a detached slot to the free list.
     * @param index Slot whose callback and queue membership have been removed.
     */
    void Release(TimerIndex index) noexcept {
        auto& entry     = (*this)[index];
        entry.location_ = TimerLocation::FREE;

        // Never wrap generation numbers, even when the same slot is reused indefinitely.
        if (entry.generation_ != std::numeric_limits<std::uint32_t>::max()) {
            entry.previous_ = free_;
            free_           = index;
        }
    }

    /**
     * @brief Access a previously allocated slot.
     * @param index Allocated slot index.
     * @return Slot whose address remains stable until storage destruction.
     */
    [[nodiscard]] TimerEntry& operator[](TimerIndex index) const noexcept {
        return pages_[index / page_size_]->entries_[index % page_size_];
    }

    /**
     * @brief Access the callable owned by a previously allocated slot.
     * @param index Allocated slot index.
     * @return Stable callable storage, empty while the slot is free or invoking.
     */
    [[nodiscard]] TimerCallback& CallbackAt(TimerIndex index) noexcept {
        return pages_[index / page_size_]->payloads_[index % page_size_].first;
    }

    /**
     * @brief Access the repeat interval separately from frequently compared queue keys.
     * @param index Allocated slot index.
     * @return Repeat period in milliseconds, or zero for a one-shot timer.
     */
    [[nodiscard]] std::uint64_t& IntervalAt(TimerIndex index) noexcept {
        return pages_[index / page_size_]->payloads_[index % page_size_].second;
    }

    /**
     * @brief Validate an index before accessing its slot.
     * @param index Candidate slot index.
     * @return True if this index has ever been allocated.
     */
    [[nodiscard]] bool Contains(TimerIndex index) const noexcept {
        return index < next_;
    }

private:

    /**
     * @brief Slots allocated at a time. A power of two keeps address calculation inexpensive.
     */
    static constexpr TimerIndex page_size_ = 1024;

    /**
     * @brief Keep deadline and link lookups dense while retaining stable callable addresses.
     */
    struct Page {
        /**
         * @brief Timer metadata indexed by each slot's position within the page.
         */
        std::array<TimerEntry, page_size_> entries_;

        /**
         * @brief Keep a callback and its interval together for a single lookup at dispatch.
         */
        std::array<std::pair<TimerCallback, std::uint64_t>, page_size_> payloads_;
    };

    /**
     * @brief Owns allocated slot pages without relocating existing callables.
     */
    std::vector<std::unique_ptr<Page>> pages_;

    /**
     * @brief Head of the chain of released slot indexes available for reuse.
     */
    TimerIndex free_ = kNoTimer;

    /**
     * @brief Next never-used slot index.
     */
    TimerIndex next_ = 0;
};

}  // namespace XOS::Common::Detail

#endif  // COMMON_TIMER_TIMER_STORAGE_H
