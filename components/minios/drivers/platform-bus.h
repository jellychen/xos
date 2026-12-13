/**
 * @file platform-bus.h
 * @brief Early board bus and its dedicated console device.
 */

#ifndef MINIOS_DRIVERS_PLATFORM_BUS_H
#define MINIOS_DRIVERS_PLATFORM_BUS_H

#include "drivers/driver-bus.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Board hardware identifiers independent of VirtIO device numbers.
 */
enum : uint32_t {
    /**
     * @brief PrimeCell UART on ARM boards.
     */
    kPlatformPl011 = 1,

    /**
     * @brief PC port or Malta CBUS 16550 UART.
     */
    kPlatform16550 = 2
};

/**
 * @brief Returns the platform's boot-time device registry.
 * @return Kernel-lifetime registry owned by the boot CPU.
 */
[[nodiscard]] DriverBus& PlatformBus() noexcept;

/**
 * @brief Probes the mandatory boot console or halts before first use.
 * @param driver Board-selected built-in serial driver.
 * @param resource UART mapping, interrupt line and divisor.
 */
void BindConsole(const Driver& driver, const DeviceResource& resource) noexcept;

/**
 * @brief Masks the receive source through the bound console's IRQ callback.
 */
void DispatchConsole() noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
