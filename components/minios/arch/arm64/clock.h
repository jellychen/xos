/**
 * @file clock.h
 * @brief AArch64 physical clock shared by scheduler and protocol wakeups.
 */

#ifndef MINIOS_ARCH_ARM64_CLOCK_H
#define MINIOS_ARCH_ARM64_CLOCK_H

#include "abi/time.h"

#include <stdint.h>

namespace XOS::MiniOS::Detail {

/*
 * The physical timer is separate from the scheduler's virtual time-slice timer.
 */
constexpr unsigned kDeadlineTimerIrq = 30;

/**
 * @brief Enables the physical counter and its one-shot interrupt.
 */
void InitializeClock() noexcept;

/**
 * @brief Reads the physical counter.
 * @return Current counter ticks.
 */
[[nodiscard]] uint64_t CounterNow() noexcept;

/**
 * @brief Cumulative suspend duration in counter ticks.
 */
[[nodiscard]] uint64_t SuspendedTicks() noexcept;

/**
 * @brief Freeze monotonic time across the idle interval while preserving boot time.
 */
void ResumeClock(uint64_t start) noexcept;

/**
 * @brief Converts a short interval to physical ticks.
 * @param seconds Interval in seconds.
 * @return Counter ticks in the interval.
 */
[[nodiscard]] uint64_t CounterInterval(unsigned seconds) noexcept;

/**
 * @brief Reads a clock or its resolution.
 * @param clock Realtime or monotonic clock ID.
 * @param resolution True to return one clock period.
 * @param result Output in the POSIX timespec representation.
 * @return True when the requested clock exists.
 */
[[nodiscard]] bool ReadClock(int clock, bool resolution, Abi::TimeValue& result) noexcept;

/**
 * @brief Converts an interval or absolute monotonic time to an absolute counter deadline.
 * @param time Nonnegative seconds and a valid nanosecond fraction.
 * @param absolute True when time is relative to the monotonic epoch rather than now.
 * @param deadline Output absolute counter tick, rounded up to the next tick.
 * @return True when the deadline is representable.
 */
[[nodiscard]] bool
ClockDeadline(const Abi::TimeValue& time, bool absolute, uint64_t& deadline) noexcept;

/**
 * @brief Updates the next protocol deadline.
 * @param deadline Absolute counter tick, or zero if no protocol work is pending.
 */
void SetNetworkDeadline(uint64_t deadline) noexcept;

/**
 * @brief Updates the earliest timeout among sleeping threads.
 * @param deadline Absolute counter tick, or zero if no timed wait is pending.
 */
void SetThreadDeadline(uint64_t deadline) noexcept;

/**
 * @brief Acknowledges the hardware timer while retaining both sources' deadlines.
 */
void AcknowledgeDeadline() noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
