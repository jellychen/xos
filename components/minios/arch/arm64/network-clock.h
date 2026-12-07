/**
 * @file network-clock.h
 * @brief Monotonic clock and one-shot wakeups for network protocol deadlines.
 */

#ifndef MINIOS_ARCH_ARM64_NETWORK_CLOCK_H
#define MINIOS_ARCH_ARM64_NETWORK_CLOCK_H

#include <stdint.h>

namespace XOS::MiniOS::Detail {

// The non-secure EL1 physical timer is independent of the scheduler's virtual timer.
constexpr unsigned kNetworkTimerIrq = 30;

/**
 * @brief Enables the physical timer interrupt route on the boot CPU.
 */
void InitializeNetworkClock() noexcept;

/**
 * @brief Reads the monotonic counter.
 * @return Physical counter ticks.
 */
[[nodiscard]] uint64_t NetworkNow() noexcept;

/**
 * @brief Converts a bounded interval into counter units.
 * @param seconds Interval in seconds.
 * @return Ticks at the current counter frequency.
 */
[[nodiscard]] uint64_t NetworkInterval(unsigned seconds) noexcept;

/**
 * @brief Arms the next network deadline, or disables its interrupt.
 * @param deadline Absolute counter value, or zero to disable the timer.
 */
void SetNetworkDeadline(uint64_t deadline) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
