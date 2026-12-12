/**
 * @file timer-wheel.cc
 * @brief Advances the hierarchical wheel without walking empty millisecond slots.
 */

#include "timer-wheel.h"

#include <algorithm>
#include <bit>
#include <limits>

namespace XOS::Common::Detail {

/**
 * @brief Initialize the wheel against the scheduler's clock and slots.
 * @param storage Slot storage that outlives the wheel.
 * @param now Initial millisecond cursor.
 */
TimerWheel::TimerWheel(const TimerStorage& storage, std::uint64_t now) noexcept
    : storage_(storage), cursor_(now) {
}

/**
 * @brief Queue a timer as a direct arrival in its canonical bucket.
 * @param index Detached timer slot.
 */
void TimerWheel::Add(TimerIndex index) noexcept {
    Place(index, false);
}

/**
 * @brief Queue a timer at the highest deadline digit that differs from the cursor.
 * @param index Detached timer slot.
 * @param migrated True when moving an older entry from a coarser bucket.
 */
void TimerWheel::Place(TimerIndex index, bool migrated) noexcept {
    // A timer already due belongs to the current base slot.
    auto&      entry    = storage_[index];
    const auto deadline = std::max(entry.deadline_, cursor_);
    const auto width    = static_cast<unsigned>(std::bit_width(deadline ^ cursor_));
    const auto level    = (std::max(width, 1u) - 1) / bits_per_level_;
    const auto slot     = static_cast<unsigned>(deadline >> (level * bits_per_level_)) & slot_mask_;
    const auto bucket   = level * slot_count_ + slot;

    // When the cursor opens this range, subsequent direct arrivals are newer than every
    // entry in the source bucket. Keeping two lists preserves FIFO across a paused cascade.
    const auto bit = std::uint64_t{1} << slot;
    if ((occupied_[level] & bit) == 0 || entry.deadline_ < minimum_[bucket]) {
        minimum_[bucket]       = entry.deadline_;
        minimum_count_[bucket] = 1;
    } else if (entry.deadline_ == minimum_[bucket]) {
        // A fresh entry at a stale lower bound makes that bound exact again.
        ++minimum_count_[bucket];
    }

    auto& list = migrated ? migrated_[bucket] : buckets_[bucket];
    list.Push(storage_, index);
    entry.bucket_ = static_cast<std::uint16_t>(migrated ? bucket | migrated_bit_ : bucket);
    occupied_[level] |= bit;
    levels_ |= 1u << level;
}

/**
 * @brief Select the first migrated entry, followed by direct arrivals in FIFO order.
 * @param bucket Bucket index across all wheel levels.
 * @return Oldest entry, or kNoTimer when both lists are empty.
 */
TimerIndex TimerWheel::Front(unsigned bucket) const noexcept {
    const auto older = migrated_[bucket].Front();
    return older != kNoTimer ? older : buckets_[bucket].Front();
}

/**
 * @brief Unlink a slot and clear the occupied bits when its bucket becomes empty.
 * @param index Slot queued in this wheel.
 */
void TimerWheel::Remove(TimerIndex index) noexcept {
    const auto& entry  = storage_[index];
    const auto  tagged = static_cast<unsigned>(entry.bucket_);
    const auto  bucket = tagged & ~migrated_bit_;
    auto&       list   = (tagged & migrated_bit_) ? migrated_[bucket] : buckets_[bucket];
    if (entry.deadline_ == minimum_[bucket]) {
        --minimum_count_[bucket];
    }
    list.Remove(storage_, index);
    if (Front(bucket) == kNoTimer) {
        const auto level = bucket / slot_count_;
        occupied_[level] &= ~(std::uint64_t{1} << (bucket & slot_mask_));
        if (occupied_[level] == 0) {
            levels_ &= ~(1u << level);
        }
    }
}

/**
 * @brief Find the first occupied bucket by ascending level and slot.
 * @return Bucket index for a nonempty wheel.
 */
unsigned TimerWheel::FirstOccupiedBucket() const noexcept {
    // Finer levels come first because their higher timestamp digits still match the cursor.
    const auto level = static_cast<unsigned>(std::countr_zero(levels_));
    const auto slot  = static_cast<unsigned>(std::countr_zero(occupied_[level]));
    return level * slot_count_ + slot;
}

/**
 * @brief Look for a due timer without walking the bucket.
 * @param bucket Occupied bucket index.
 * @param now Latest eligible deadline in milliseconds.
 * @return True when the minimum or the list head proves that work is already due.
 */
bool TimerWheel::HasDueTimer(unsigned bucket, std::uint64_t now) const noexcept {
    return minimum_[bucket] <= now &&
           (minimum_count_[bucket] != 0 || storage_[Front(bucket)].deadline_ <= now);
}

/**
 * @brief Refresh a bucket whose last timer at the cached minimum was removed.
 * @param bucket Occupied bucket index.
 * @return Exact minimum deadline in milliseconds.
 */
std::uint64_t TimerWheel::BucketDeadline(unsigned bucket) noexcept {
    if (minimum_count_[bucket] != 0) {
        return minimum_[bucket];
    }

    // New inserts and migrations maintain a lower bound. Only a query needs to repair it.
    auto       deadline = std::numeric_limits<std::uint64_t>::max();
    TimerIndex count    = 0;
    for (auto index : std::array{migrated_[bucket].Front(), buckets_[bucket].Front()}) {
        while (index != kNoTimer) {
            const auto& entry = storage_[index];
            if (entry.deadline_ < deadline) {
                deadline = entry.deadline_;
                count    = 1;
            } else if (entry.deadline_ == deadline) {
                ++count;
            }
            index = entry.next_;
        }
    }
    minimum_[bucket]       = deadline;
    minimum_count_[bucket] = count;
    return deadline;
}

/**
 * @brief Read the next wakeup across both sides of a partial migration.
 * @param now Current timestamp in milliseconds.
 * @return Earliest pending deadline clamped to now, or std::nullopt when empty.
 */
std::optional<std::uint64_t> TimerWheel::NextWakeup(std::uint64_t now) noexcept {
    if (levels_ == 0) {
        return std::nullopt;
    }

    const auto first = FirstOccupiedBucket();
    const bool overlap =
        cascading_ != no_bucket_ && cascading_ != first && Front(cascading_) != kNoTimer;
    // Any due entry suffices for a zero wait, avoiding a repair while processing a backlog.
    if (HasDueTimer(first, now) || (overlap && HasDueTimer(cascading_, now))) {
        return now;
    }

    auto next = BucketDeadline(first);
    // Only the current cascade can overlap the range of the first canonical bucket.
    if (overlap && minimum_[cascading_] < next) {
        next = std::min(next, BucketDeadline(cascading_));
    }
    return std::max(next, now);
}

/**
 * @brief Find the next occupied boundary or make bounded progress migrating a bucket.
 * @param now Latest eligible deadline in milliseconds.
 * @param cutoff Last eligible queue insertion order.
 * @param remaining Budget decremented for each extracted or cascaded slot.
 * @return Due slot index, or kNoTimer when no callback can be dispatched in this step.
 */
TimerIndex
TimerWheel::Take(std::uint64_t now, std::uint64_t cutoff, std::size_t& remaining) noexcept {
    while (remaining > 0) {
        if (cascading_ != no_bucket_) {
            const auto index = Front(cascading_);
            if (index != kNoTimer) {
                const auto& entry = storage_[index];
                const bool  due   = entry.deadline_ <= cursor_;
                if (due && entry.order_ > cutoff) {
                    break;
                }

                // Drain the source ahead of direct arrivals at this boundary. New timers
                // go to their canonical buckets, so they cannot prolong this cascade.
                Remove(index);
                --remaining;
                if (due) {
                    return index;
                }
                Place(index, true);
                continue;
            }
            cascading_ = no_bucket_;
        }

        // The current base slot is due even when the clock has not advanced again.
        const auto ready = Front(static_cast<unsigned>(cursor_) & slot_mask_);
        if (ready != kNoTimer) {
            if (storage_[ready].order_ > cutoff) {
                break;
            }
            Remove(ready);
            --remaining;
            return ready;
        }

        if (levels_ == 0) {
            break;
        }

        const auto bucket   = FirstOccupiedBucket();
        const auto level    = bucket / slot_count_;
        const auto slot     = bucket & slot_mask_;
        const auto shift    = level * bits_per_level_;
        const auto prefix   = (cursor_ >> shift) & ~std::uint64_t{slot_mask_};
        const auto boundary = (prefix | slot) << shift;
        if (boundary > now) {
            break;
        }

        cursor_ = boundary;
        if (level != 0) {
            cascading_ = bucket;
        }
    }
    return kNoTimer;
}

}  // namespace XOS::Common::Detail
