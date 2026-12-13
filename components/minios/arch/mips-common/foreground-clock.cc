/**
 * @file foreground-clock.cc
 * @brief Malta CP0 Count and the ISA calendar behind the PCI I/O window.
 */

#include "arch/foreground-clock.h"

#include "drivers/cmos-clock.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Reads CP0 Count without changing Compare.
 * @return Low 32 bits of elapsed ticks.
 */
uint64_t BoardCounter() noexcept {
    uint32_t count;
    asm volatile("mfc0 %0, $9" : "=r"(count));
    return count;
}

/**
 * @brief Reads a calendar snapshot using the Malta uncached ISA window.
 * @return UTC epoch seconds.
 */
uint64_t BoardEpoch() noexcept {
    return ReadCalendar([](uint8_t index) {
        auto* ports = reinterpret_cast<volatile uint8_t*>(0xb8000070);
        ports[0]    = index;
        return ports[1];
    });
}

}  // namespace XOS::MiniOS::Detail
