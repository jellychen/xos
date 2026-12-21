/**
 * @file foreground-clock.cc
 * @brief CLINT monotonic counter and Goldfish wall time for RV64 virt.
 */

#include "arch/foreground-clock.h"
#include "arch/riscv64/virt.h"
#include "drivers/mmio.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Selects the virt machine timebase.
 * @return Counter ticks per second.
 */
uint32_t StartBoardCounter() noexcept {
    return Virt::Frequency();
}

/**
 * @brief Reads the naturally aligned 64-bit machine counter.
 * @return Shared monotonic time in ticks.
 */
uint64_t BoardCounter() noexcept {
    return *reinterpret_cast<volatile uint64_t*>(Virt::kTime);
}

/**
 * @brief Reads the low RTC word first to latch the matching high word.
 * @return Wall time in whole seconds since the epoch.
 */
uint64_t BoardEpoch() noexcept {
    const uint64_t lo = Mmio32(Virt::kRtc);
    const uint64_t hi = Mmio32(Virt::kRtc + 4);
    return ((hi << 32) | lo) / 1000000000;
}

}  // namespace XOS::MiniOS::Detail
