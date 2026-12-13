/**
 * @file user-query.h
 * @brief User queries that can execute within an AArch64 CPU's active address space.
 */

#ifndef MINIOS_ARCH_ARM64_USER_QUERY_H
#define MINIOS_ARCH_ARM64_USER_QUERY_H

#include "arch/arm64/user-context.h"
#include "abi/syscall.h"
#include "compat/aarch64/call.h"

namespace XOS::MiniOS::Detail {

class AddressSpace;
struct Thread;

/**
 * @brief Recognizes the shared futex entry in either syscall namespace.
 */
constexpr bool IsUserFutex(bool compat, uint64_t number) noexcept {
    return number == (compat ? static_cast<uint64_t>(CompatCall::FUTEX)
                             : static_cast<uint64_t>(Abi::Syscall::FUTEX));
}

/**
 * @brief Recognizes the voluntary scheduler handoff in either syscall namespace.
 * @param compat True for the compatibility AArch64 ABI.
 * @param number User syscall number.
 * @return True for sched_yield.
 */
constexpr bool IsUserYield(bool compat, uint64_t number) noexcept {
    return number == (compat ? static_cast<uint64_t>(CompatCall::SCHED_YIELD)
                             : static_cast<uint64_t>(Abi::Syscall::YIELD));
}

/**
 * @brief Handles one private page operation on a worker with exclusive page table access.
 * @param thread Retained process thread.
 * @param frame Saved user registers, unchanged on fallback.
 * @return True when the worker has completed the syscall.
 */
[[nodiscard]] bool TryWorkerMapping(Thread& thread, UserContext& frame) noexcept;

/**
 * @brief Handles local queries using only state stable for the current dispatch.
 * @param thread Current thread whose address space and descriptor table are retained.
 * @param frame Saved user registers receiving the result on success.
 * @return True after handling the query, or false when serialized processing is required.
 */
[[nodiscard]] bool TryUserQuery(const Thread& thread, UserContext& frame) noexcept;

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
