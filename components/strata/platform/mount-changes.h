/**
 * @file mount-changes.h
 * @brief Bounded invalidation hints from host writes to read-only catalog observers.
 */

#ifndef STRATA_PLATFORM_MOUNT_CHANGES_H
#define STRATA_PLATFORM_MOUNT_CHANGES_H

#include <array>
#include <atomic>
#include <cstdint>

namespace XOS::Strata::Platform {

/**
 * @brief Independent of persistent version numbers and the lifetime of mounted handles.
 * @details Bucket collisions can trigger an additional read, never hide a modification.
 * The observer samples before a read so a concurrent mutation schedules another read.
 */
class MountChanges final {
public:

    /**
     * @brief Observe the current change stamp for this mount attempt.
     * @param workspace Stable catalog identity, zero for a single-volume mount.
     * @return An equality token valid only within the lifetime of this mount.
     */
    [[nodiscard]] std::uint64_t Sample(std::int64_t workspace) const noexcept {
        return stamps_[static_cast<std::uint64_t>(workspace) % stamps_.size()].load(
            std::memory_order_acquire);
    }

    /**
     * @brief Publish completion of a successful host mutation.
     * @param workspace Catalog identity of the changed workspace.
     */
    void Publish(std::int64_t workspace) noexcept {
        stamps_[static_cast<std::uint64_t>(workspace) % stamps_.size()].fetch_add(
            1, std::memory_order_release);
    }

private:

    /** @brief Fixed-size hints with no allocation or mutex on the I/O path. */
    std::array<std::atomic<std::uint64_t>, 64> stamps_{};
};

}  // namespace XOS::Strata::Platform

#endif  // STRATA_PLATFORM_MOUNT_CHANGES_H
