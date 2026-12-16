/**
 * @file payload-slices.h
 * @brief Bounded hash checkpoints shared by raw pages of different open files.
 */

#ifndef STRATA_FS_PAYLOAD_SLICES_H
#define STRATA_FS_PAYLOAD_SLICES_H

#include "slice-record.h"

namespace XOS::Strata::Detail {

/**
 * @brief Single-owner, fixed-size cache protected by the volume mutex.
 * @details Entries are searched only after resolving the current payload in metadata.
 */
class PayloadSlices {
public:

    /**
     * @brief Do not allocate space until a working set exceeds the cache.
     */
    PayloadSlices() = default;

    /**
     * @brief Disallow copying a reservation.
     * @param other Noncopyable cache.
     */
    PayloadSlices(const PayloadSlices& other) = delete;

    /**
     * @brief Disallow sharing storage between workspaces.
     * @param other Noncopyable cache.
     * @return Assignment is disabled.
     */
    PayloadSlices& operator=(const PayloadSlices& other) = delete;

    /**
     * @brief Release the cache with the workspace.
     */
    ~PayloadSlices() {
        Clear();
    }

    /**
     * @brief Invalidate all saved addresses and surrender the entire reservation.
     */
    void Clear() noexcept {
        delete[] slots_;
        slots_ = nullptr;
        count_ = 0;
    }

    /**
     * @brief Whether a reservation has already been charged.
     * @return True for an allocated index.
     */
    [[nodiscard]] bool Active() const noexcept {
        return slots_ != nullptr;
    }

    /**
     * @brief Report the exact charge to the workspace cache.
     * @return Bytes occupied by the allocated slots.
     */
    [[nodiscard]] Number Charge() const noexcept {
        return static_cast<Number>(count_ * sizeof(SliceRecord));
    }

    /**
     * @brief Charge only allocated bytes and retain ordinary reads on allocation failure.
     * @param budget Available bytes within the workspace grant.
     * @return Incremental bytes used.
     */
    [[nodiscard]] Number Reserve(std::size_t budget) noexcept {
        const auto count = budget / sizeof(SliceRecord);
        if (slots_ || !count || budget > (8U << 20)) {
            return 0;
        }
        slots_ = new (std::nothrow) SliceRecord[count];
        if (!slots_) {
            return 0;
        }
        count_ = count;
        return static_cast<Number>(count * sizeof(SliceRecord));
    }

    /**
     * @brief Probe up to four slots using the immutable payload ID as the page key.
     * @param payload Positive payload identity resolved in this transaction.
     * @param epoch Current physical generation, including relocations.
     * @return Candidate for the same payload, or an unpublished victim. Null if unavailable.
     * @details A candidate from an earlier epoch is only a hash hint. Resolve and
     * compare the complete current payload descriptor before binding a new epoch.
     */
    [[nodiscard]] SliceRecord* Slot(Number payload, std::uint64_t epoch) noexcept {
        if (!slots_ || payload <= 0 || (epoch & 1)) {
            return nullptr;
        }
        auto  index  = static_cast<std::uint64_t>(payload) % count_;
        auto* victim = &slots_[index];
        for (unsigned i = 0; i < 4; ++i) {
            auto& slot = slots_[index];
            if (slot.page_ == payload) {
                return &slot;
            }
            if (slot.page_ < 0 || slot.epoch_ != epoch) {
                victim = &slot;
            }
            if (++index == count_) {
                index = 0;
            }
        }
        victim->page_ = -1;
        return victim;
    }

private:

    /**
     * @brief Owned slots and their count. Negative keys are unpublished.
     */
    SliceRecord* slots_ = nullptr;
    std::size_t  count_ = 0;
};

}

#endif
