/**
 * @file foreground-clock.h
 * @brief Monotonic deadlines for foreground scheduler waits.
 */

#ifndef MINIOS_PROCESS_FOREGROUND_CLOCK_H
#define MINIOS_PROCESS_FOREGROUND_CLOCK_H

#include "user/include/timespec.h"

#include <stdint.h>

namespace XOS::MiniOS::Detail {

/**
 * @brief Initializes the epoch or reconciles short counters after an idle interval.
 */
void RefreshForegroundClock() noexcept;

/**
 * @brief Reads elapsed time on the scheduler owner.
 * @return Monotonic nanoseconds.
 */
[[nodiscard]] uint64_t ForegroundNow() noexcept;

/**
 * @brief Reads a clock or its smallest measurable interval.
 * @param clock Native clock selector.
 * @param resolution True for a resolution query.
 * @param output Receives the native timestamp on success.
 * @return Zero or a negative ABI error.
 */
[[nodiscard]] int ForegroundTime(uintptr_t clock, bool resolution, timespec& output) noexcept;

/**
 * @brief Translates relative durations and absolute timestamps to monotonic time.
 * @param clock Native clock selector.
 * @param flags Relative or absolute mode.
 * @param request Timestamp copied from the caller.
 * @param deadline Receives the expiration time in nanoseconds, zero if already due.
 * @return Zero or a negative ABI error.
 */
[[nodiscard]] int ForegroundDeadline(
    uintptr_t       clock,
    uintptr_t       flags,
    const timespec& request,
    uint64_t&       deadline) noexcept;

/**
 * @brief Divides a wide duration by a positive frequency on freestanding 32-bit CPUs.
 * @param value Unsigned duration.
 * @param divisor Frequency or scale no greater than one billion.
 * @return Integer quotient rounded down.
 */
[[nodiscard]] uint64_t DivideDuration(uint64_t value, uint32_t divisor) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif  // MINIOS_PROCESS_FOREGROUND_CLOCK_H
