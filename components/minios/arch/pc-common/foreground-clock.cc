/**
 * @file foreground-clock.cc
 * @brief PC high precision event timer and CMOS calendar.
 */

#include "arch/foreground-clock.h"

#include "drivers/cmos-clock.h"
#include "drivers/mmio.h"

namespace XOS::MiniOS::Detail {

/*
 * Uncached supervisor mapping of the PC timer at physical address 0xfed00000.
 */
constexpr uintptr_t kHpet = 0x00900000;

/**
 * @brief Enables the PC board counter, leaving PIT interrupts in legacy mode.
 * @return Frequency in Hz, or zero if the expected board timer is missing.
 */
uint32_t StartBoardCounter() noexcept {
    if (Mmio32(kHpet + 4) != 10000000) {
        return 0;
    }
    Mmio32(kHpet + 0x10) = 1;
    return 100000000;
}

/**
 * @brief Retries when the low half wraps between register reads.
 * @return Consistent 64-bit main counter.
 */
uint64_t BoardCounter() noexcept {
    for (;;) {
        const uint32_t high = Mmio32(kHpet + 0xf4);
        const uint32_t low  = Mmio32(kHpet + 0xf0);
        if (high == Mmio32(kHpet + 0xf4)) {
            return (static_cast<uint64_t>(high) << 32) | low;
        }
    }
}

/**
 * @brief Reads the PC calendar using index and data ports.
 * @return UTC epoch seconds.
 */
uint64_t BoardEpoch() noexcept {
    return ReadCalendar([](uint8_t index) {
        uint8_t value;
        asm volatile("outb %0, $0x70; inb $0x71, %0" : "=a"(value) : "0"(index) : "memory");
        return value;
    });
}

}  // namespace XOS::MiniOS::Detail
