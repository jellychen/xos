/**
 * @file adaptive-pages.h
 * @brief Contiguous ARMv6 board RAM supplied by the boot loader.
 */

#ifndef MINIOS_ARCH_ARMV6_ADAPTIVE_PAGES_H
#define MINIOS_ARCH_ARMV6_ADAPTIVE_PAGES_H

#include <stdint.h>

namespace XOS::MiniOS::Detail {

/**
 * @brief Reads the board memory tag before any kernel page is allocated.
 */
void InitializeAdaptivePages() noexcept;

/**
 * @brief Bounds the supervisor's direct mappings of the detected bank.
 * @return Exclusive physical end of RAM rounded down to whole pages.
 */
[[nodiscard]] uintptr_t AdaptiveRamEnd() noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
