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
     * @brief Four bits per level cover all 64 timestamp bits using sixteen levels and slots.
     */
    static constexpr unsigned bits_per_level_ = 4;
    static constexpr unsigned slot_count_     = 1u << bits_per_level_;
    static constexpr unsigned level_count_    = 64 / bits_per_level_;
    static constexpr unsigned slot_mask_      = slot_count_ - 1;
    static constexpr unsigned no_bucket_      = slot_count_ * level_count_;

    /**
     * @brief Entry bucket tag that records membership in the older migrated list.
     */
    static constexpr unsigned migrated_bit_ = no_bucket_;

    /**
     * @brief Slot storage, direct arrivals, and older arrivals migrated from coarser buckets.
     */
    const TimerStorage&               storage_;
    std::array<TimerList, no_bucket_> buckets_;
    std::array<TimerList, no_bucket_> migrated_;

    /**
     * @brief Minimum deadline or stale lower bound in each bucket, and count at that deadline.
     */
    std::array<std::uint64_t, no_bucket_> minimum_{};
    std::array<TimerIndex, no_bucket_>    minimum_count_{};

    /**
     * @brief Millisecond cursor and coarse bucket being migrated across calls.
     */
    std::uint64_t cursor_;
    unsigned      cascading_ = no_bucket_;

    /**
     * @brief Bit sets identifying occupied slots in each level and occupied levels.
     */
    std::array<unsigned, level_count_> occupied_{};
    unsigned                           levels_ = 0;
};

}  // namespace XOS::Common::Detail

#endif  // COMMON_TIMER_TIMER_WHEEL_H
