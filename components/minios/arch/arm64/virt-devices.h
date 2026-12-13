/**
 * @file virt-devices.h
 * @brief Arm virt MMIO slots and dedicated GIC interrupt routing.
 */

#ifndef MINIOS_ARCH_ARM64_VIRT_DEVICES_H
#define MINIOS_ARCH_ARM64_VIRT_DEVICES_H

#include "drivers/driver-bus.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Registers built-ins and scans the machine once before starting consumers.
 */
void InitializeVirtDevices() noexcept;

/**
 * @brief Reset bound transports, wait for a timer IRQ and renegotiate every queue.
 */
[[nodiscard]] bool SuspendVirtDevices(unsigned milliseconds) noexcept;

/**
 * @brief Provides read-only access to the discovered bus.
 * @return Permanent boot bus.
 */
[[nodiscard]] const DriverBus& VirtDevices() noexcept;

/**
 * @brief Looks up an interrupt owner without walking the device list.
 * @param interrupt Active GIC interrupt number.
 * @return Bound slot or null for empty, unknown or unrelated interrupts.
 */
[[nodiscard]] Device* VirtInterruptDevice(unsigned interrupt) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
