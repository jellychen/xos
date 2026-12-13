/**
 * @file foreground-clock.cc
 * @brief Free-running SP804 channel or ARM virtual counter and PL031 calendar.
 */

#include "arch/foreground-clock.h"

#include "drivers/mmio.h"

namespace XOS::MiniOS::Detail {

#if defined(MINIOS_ARM_VERSATILE)
constexpr uintptr_t kFreeTimer = 0x101e2020;
constexpr uintptr_t kCalendar  = 0x101e8000;
#else
constexpr uintptr_t kCalendar = 0x09010000;
#endif

/**
 * @brief Starts the independent second timer channel or reads CNTFRQ.
 * @return Hardware frequency in Hz.
 */
uint32_t StartBoardCounter() noexcept {
#if defined(MINIOS_ARM_VERSATILE)
    Mmio32(kFreeTimer + 8) = 0;
    Mmio32(kFreeTimer)     = UINT32_MAX;
    Mmio32(kFreeTimer + 8) = (1u << 7) | (1u << 1);
    return 1000000;
#else
    uint32_t frequency;
    asm volatile("mrc p15, 0, %0, c14, c0, 0" : "=r"(frequency));
    return frequency;
#endif
}

/**
 * @brief Converts the descending SP804 count or reads CNTVCT atomically.
 * @return Increasing native ticks.
 */
uint64_t BoardCounter() noexcept {
#if defined(MINIOS_ARM_VERSATILE)
    return ~Mmio32(kFreeTimer + 4);
#else
    uint32_t low, high;
    asm volatile("isb; mrrc p15, 1, %0, %1, c14" : "=r"(low), "=r"(high) : : "memory");
    return (static_cast<uint64_t>(high) << 32) | low;
#endif
}

/**
 * @brief Reads the PL031 data register.
 * @return UTC epoch seconds.
 */
uint64_t BoardEpoch() noexcept {
    return Mmio32(kCalendar);
}

}  // namespace XOS::MiniOS::Detail
