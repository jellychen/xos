/**
 * @file event-wait.h
 * @brief POSIX descriptor and clock operations with restartable deadlines.
 */

#ifndef MINIOS_PROCESS_EVENT_WAIT_H
#define MINIOS_PROCESS_EVENT_WAIT_H

#include "process/thread.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Reads the chosen clock or its resolution into checked user memory.
 * @param thread Calling thread.
 * @param clock Requested clock ID.
 * @param output User result address.
 * @param resolution True for clock_getres rather than clock_gettime.
 * @return Zero or a negative ABI error.
 */
[[nodiscard]] int
GetUserClock(Thread& thread, int clock, uintptr_t output, bool resolution) noexcept;

/**
 * @brief Starts or resumes a POSIX sleep using its original deadline.
 * @param thread Calling thread.
 * @param args Saved registers with clock, flags and requested timespec address.
 * @return Zero, a negative error, or the internal wait marker.
 */
[[nodiscard]] int SleepUntil(Thread& thread, const uint64_t* args) noexcept;

/**
 * @brief Scans a bounded user descriptor array or stores a deadline and parks the caller.
 * @param thread Calling thread.
 * @param address User pollfd array.
 * @param count Entry count.
 * @param timeout Milliseconds to wait, or a negative value for an indefinite wait.
 * @return Ready descriptor count, a negative error, or the internal wait marker.
 */
[[nodiscard]] int
PollDescriptors(Thread& thread, uintptr_t address, uint64_t count, int timeout) noexcept;

/**
 * @brief Scans pollfd entries using a precise relative timeout and optional signal mask.
 * @param thread Calling thread.
 * @param args User array, entry count, optional timespec, mask, and mask width.
 * @return Ready count, a negative error, or the internal wait marker.
 */
[[nodiscard]] int PollSignalDescriptors(Thread& thread, const uint64_t* args) noexcept;

/**
 * @brief Projects readiness back onto the three select descriptor sets.
 * @param thread Calling thread and deadline owner.
 * @param args Descriptor limit, the three set addresses, and optional timespec.
 * @param mask Optional user signal set.
 * @param maskBytes Signal set width if mask is supplied.
 * @return Total ready bits, a negative error, or the internal wait marker.
 */
[[nodiscard]] int SelectDescriptors(
    Thread&         thread,
    const uint64_t* args,
    uintptr_t       mask,
    uint64_t        maskBytes) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
