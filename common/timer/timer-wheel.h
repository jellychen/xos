/**
 * @file timer-wheel.h
 * @brief Declares an allocation-free hierarchical millisecond timing wheel.
 */

#ifndef COMMON_TIMER_TIMER_WHEEL_H
#define COMMON_TIMER_TIMER_WHEEL_H

#include "timer-list.h"

#include <array>
#include <optional>

namespace XOS::Common::Detail {

/**
 * @brief Uses occupied buckets to jump across empty time and cascade work incrementally.
 */
class TimerWheel final {
public:

    /**
     * @brief Create an empty wheel at the specified cursor.
     * @param storage Slot storage that outlives the wheel.
     * @param now Initial timestamp in milliseconds.
     */
    TimerWheel(const TimerStorage& storage, std::uint64_t now) noexcept;

    /**
     * @brief Place a detached entry in the appropriate deadline bucket.
     * @param index Detached timer slot.
     */
    void Add(TimerIndex index) noexcept;

    /**
     * @brief Remove an entry from its recorded bucket.
     * @param index Slot currently queued in the wheel.
     */
    void Remove(TimerIndex index) noexcept;

    /**
     * @brief Read the wakeup time without advancing the wheel.
     * @param now Current timestamp in milliseconds.
     * @return Earliest pending deadline clamped to now, or std::nullopt when empty.
     */
    [[nodiscard]] std::optional<std::uint64_t> NextWakeup(std::uint64_t now) noexcept;

    /**
     * @brief Extract the next due slot while respecting the work allowance.
     * @param now Latest eligible deadline in milliseconds.
     * @param cutoff Last eligible queue insertion order.
     * @param remaining Budget decremented for each extracted or cascaded slot.
     * @return Due slot index, or kNoTimer if none is ready within the remaining budget.
     */
    [[nodiscard]] TimerIndex
    Take(std::uint64_t now, std::uint64_t cutoff, std::size_t& remaining) noexcept;

private:

    /**
     * @brief Enqueue an entry into its canonical bucket for the current cursor.
     * @param index Detached timer slot.
     * @param migrated True when moving an older entry from a coarser bucket.
     */
    void Place(TimerIndex index, bool migrated) noexcept;

    /**
     * @brief Select the oldest entry in a bucket, giving migrated entries precedence.
     * @param bucket Bucket index across all wheel levels.
     * @return Oldest entry, or kNoTimer when both lists are empty.
     */
    [[nodiscard]] TimerIndex Front(unsigned bucket) const noexcept;

    /**
     * @brief Find the first occupied bucket in cursor order.
     * @return Bucket index. The wheel must contain at least one queued timer.
     */
    [[nodiscard]] unsigned FirstOccupiedBucket() const noexcept;

    /**
     * @brief Check for a known due timer without repairing a stale minimum.
     * @param bucket Occupied bucket index.
     * @param now Latest eligible deadline in milliseconds.
     * @return True if the cached minimum or the head is due.
     */
    [[nodiscard]] bool HasDueTimer(unsigned bucket, std::uint64_t now) const noexcept;

    /**
     * @brief Read or rebuild the earliest deadline of an occupied bucket.
     * @param bucket Occupied bucket index across all levels.
     * @return Exact bucket minimum in milliseconds.
     */
    [[nodiscard]] std::uint64_t BucketDeadline(unsigned bucket) noexcept;

    /**
     * @brief Six timestamp bits select one of 64 slots using a single occupancy word per level.
     */
    static constexpr unsigned bits_per_level_ = 6;

    /**
     * @brief Number of deadline buckets in each wheel level.
     */
    static constexpr unsigned slot_count_ = 1u << bits_per_level_;

    /**
     * @brief Number of levels required to index a full 64-bit timestamp.
     */
    static constexpr unsigned level_count_ = (64 + bits_per_level_ - 1) / bits_per_level_;

    /**
     * @brief Mask used to extract the bucket index within a level.
     */
    static constexpr unsigned slot_mask_ = slot_count_ - 1;

    /**
     * @brief Sentinel beyond the last valid bucket index.
     */
    static constexpr unsigned no_bucket_ = slot_count_ * level_count_;

    /**
     * @brief Entry bucket tag that records membership in the older migrated list.
     */
    static constexpr unsigned migrated_bit_ = 1u << 15;

    /**
     * @brief Borrowed storage that retains timer entries for all indexed lists.
     */
    const TimerStorage& storage_;

    /**
     * @brief Lists of timers inserted directly into each bucket.
     */
    std::array<TimerList, no_bucket_> buckets_;

    /**
     * @brief Lists of older timers moved down from coarser buckets.
     */
    std::array<TimerList, no_bucket_> migrated_;

    /**
     * @brief Cached minimum deadline or stale lower bound for each bucket.
     */
    std::array<std::uint64_t, no_bucket_> minimum_{};

    /**
     * @brief Number of entries contributing to each bucket's cached minimum.
     */
    std::array<TimerIndex, no_bucket_> minimum_count_{};

    /**
     * @brief Last wheel position processed, in milliseconds.
     */
    std::uint64_t cursor_;

    /**
     * @brief Coarse bucket undergoing migration, or the no-bucket sentinel.
     */
    unsigned cascading_ = no_bucket_;

    /**
     * @brief Bit mask of occupied slots in each wheel level.
     */
    std::array<std::uint64_t, level_count_> occupied_{};

    /**
     * @brief Bit mask with one bit per wheel level containing at least one occupied slot.
     */
    unsigned levels_ = 0;
};

}  // namespace XOS::Common::Detail

#endif  // COMMON_TIMER_TIMER_WHEEL_H
