/**
 * @file virt.h
 * @brief RV64 virt physical addresses and local hardware identifiers.
 */

#ifndef MINIOS_ARCH_RISCV64_VIRT_H
#define MINIOS_ARCH_RISCV64_VIRT_H

#include <stdint.h>

namespace XOS::MiniOS::Detail::Virt {

constexpr uintptr_t kRtc      = 0x101000;
constexpr uintptr_t kSoftware = 0x2000000;
constexpr uintptr_t kCompare  = 0x2004000;
constexpr uintptr_t kTime     = 0x200bff8;
constexpr uintptr_t kPlic     = 0xc000000;
constexpr uintptr_t kUart     = 0x10000000;
constexpr unsigned  kUartIrq  = 10;

/**
 * @brief Reports the contiguous hart range advertised by firmware.
 * @return Number of possible foreground CPUs, capped at the board limit.
 */
[[nodiscard]] unsigned HartCount() noexcept;

/**
 * @brief Returns the CLINT timebase from the boot device tree.
 * @return Ticks per second, using the virt board default if absent.
 */
[[nodiscard]] uint32_t Frequency() noexcept;

/**
 * @brief Reads the local machine hart index.
 * @return Contiguous CPU number on the virtual board.
 */
inline unsigned Hart() noexcept {
    uintptr_t id;
    asm volatile("csrr %0, mhartid" : "=r"(id));
    return static_cast<unsigned>(id);
}

/**
 * @brief Installs the shared user address space on the current hart.
 * @return True if Sv39 is available and the root was accepted.
 */
[[nodiscard]] bool ActivateMappings() noexcept;

}  // namespace XOS::MiniOS::Detail::Virt

#endif
