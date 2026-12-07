/**
 * @file mmio.h
 * @brief Typed access to board-defined, naturally aligned 32-bit MMIO registers.
 */

#ifndef MINIOS_DRIVERS_MMIO_H
#define MINIOS_DRIVERS_MMIO_H

#include <stdint.h>

namespace XOS::MiniOS::Detail {

/**
 * @brief Returns the volatile lvalue for a device register.
 * @param address Board-defined byte address of an accessible, aligned register.
 * @return Borrowed register lvalue valid while the hardware mapping remains installed.
 */
[[nodiscard]] inline volatile uint32_t& Mmio32(uintptr_t address) noexcept {
    return *reinterpret_cast<volatile uint32_t*>(address);
}

}  // namespace XOS::MiniOS::Detail

#endif
