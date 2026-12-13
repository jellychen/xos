/**
 * @file foreground-clock.h
 * @brief Board clocks sampled by the foreground scheduler owner.
 */

#ifndef MINIOS_ARCH_FOREGROUND_CLOCK_H
#define MINIOS_ARCH_FOREGROUND_CLOCK_H

#include <stdint.h>

namespace XOS::MiniOS::Detail {

/**
 * @brief Starts the free-running counter without disturbing the alarm comparator.
 * @return Counter frequency in ticks per second.
 */
[[nodiscard]] uint32_t StartBoardCounter() noexcept;

/**
 * @brief Reads the counter on the boot CPU.
 * @return Native unsigned count, wrapping at the board counter width.
 */
[[nodiscard]] uint64_t BoardCounter() noexcept;

/**
 * @brief Reads the board calendar in UTC.
 * @return Whole seconds since the Unix epoch, or zero for an invalid calendar.
 */
[[nodiscard]] uint64_t BoardEpoch() noexcept;

}  // namespace XOS::MiniOS::Detail

#endif  // MINIOS_ARCH_FOREGROUND_CLOCK_H
