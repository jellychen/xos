/**
 * @file version-index.h
 * @brief Immutable snapshot catalog cache for concurrent metadata readers.
 */

#ifndef STRATA_FS_VERSION_INDEX_H
#define STRATA_FS_VERSION_INDEX_H

#include "workspace.h"

#include <atomic>
#include <vector>

namespace XOS::Strata::Detail {

/**
 * @brief A single serialized publisher and lock-free readers of two reusable catalog slots.
 */
class VersionIndex {
public:

    /**
     * @brief Copy a pinned published catalog without taking the volume mutex.
     * @param result Owned caller storage. Concurrent readers must use distinct outputs.
     * @return False on a miss or a publishing race, allowing a serialized fallback.
     */
    bool Read(std::vector<Snapshot>& result) {
        auto slot = active_.load(std::memory_order_acquire);
        if (slot >= 2) {
            return false;
        }
        auto& pin   = pins_[slot];
        auto  count = pin.load(std::memory_order_relaxed);
        if (count >= UINT32_MAX - 1 ||
            !pin.compare_exchange_strong(count, count + 1, std::memory_order_acquire)) {
            return false;
        }

        /*
         * Pin before rechecking the index. A concurrent writer may retire this
         * slot, but cannot reuse its vector until the last reader releases it.
         */
        bool valid = active_.load(std::memory_order_acquire) == slot;
        if (valid) {
            result = views_[slot];
        }
        pin.fetch_sub(1, std::memory_order_release);
        return valid;
    }

    /**
     * @brief Retire the previous catalog before returning a successful mutation.
     */
    void Invalidate() noexcept {
        active_.store(2, std::memory_order_release);
    }

    /**
     * @brief Publish a complete catalog under the single writer lock. Never wait for readers.
     * @param input Newest-first catalog returned by a successful database scan.
     */
    void Publish(const std::vector<Snapshot>& input) {
        /*
         * The returned vector belongs to the caller. Bound both internal
         * copies even when retention exceeds the usual 64 snapshots.
         */
        if (input.size() > 128) {
            Invalidate();
            return;
        }
        for (unsigned slot = 0; slot < 2; ++slot) {
            std::uint32_t idle = 0;
            if (active_.load(std::memory_order_relaxed) != slot &&
                pins_[slot].compare_exchange_strong(idle, UINT32_MAX, std::memory_order_acquire)) {
                views_[slot] = input;
                pins_[slot].store(0, std::memory_order_release);
                active_.store(slot, std::memory_order_release);
                return;
            }
        }
    }

private:

    /**
     * @brief Index two denotes a miss. A saturated pin count reserves a writer slot.
     */
    std::atomic<std::uint32_t> active_{2}, pins_[2]{};

    /**
     * @brief Only an exclusively reserved slot may be mutated.
     */
    std::vector<Snapshot> views_[2];
};

}

#endif
