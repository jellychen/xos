/**
 * @file user-query.h
 * @brief User queries that can execute within an AArch64 CPU's active address space.
 */

#ifndef MINIOS_ARCH_ARM64_USER_QUERY_H
#define MINIOS_ARCH_ARM64_USER_QUERY_H

#include "arch/arm64/user-context.h"

namespace XOS::MiniOS::Detail {

class AddressSpace;
struct ResourceLimits;

/**
 * @brief Stable identity copied to a worker with its leased user context.
 */
struct UserQueryIdentity {
    /**
     * @brief Process and thread IDs, unchanged until the context has left all workers.
     */
    unsigned process_id_;
    unsigned thread_id_;
    /**
     * @brief True for the Linux AArch64 syscall ABI.
     */
    bool linux_abi_;
    /** @brief Immutable during a lease, since limit updates quiesce the owning process. */
    const ResourceLimits* limits_;
};

/**
 * @brief Completes a query using only its stable identity, page mappings and platform clock.
 * @param identity Caller identity for the current CPU lease.
 * @param space Borrowed page mappings retained until the worker stops.
 * @param frame User trap registers to receive the result.
 * @return True when the syscall is complete and can return on this CPU.
 */
[[nodiscard]] bool TryUserQuery(
    const UserQueryIdentity& identity,
    const AddressSpace&      space,
    UserContext&             frame) noexcept;

/**
 * @brief Completes a clock query when its output may need copy-on-write resolution.
 * @param space Quiesced caller's address space.
 * @param clock Requested clock ID.
 * @param output Destination for one clock value or zero when resolution is optional.
 * @param resolution True when querying clock granularity.
 * @return Zero or a negative ABI error.
 */
[[nodiscard]] int
WriteUserClock(AddressSpace& space, int clock, uintptr_t output, bool resolution) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
