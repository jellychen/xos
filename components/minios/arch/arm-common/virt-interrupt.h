/**
 * @file virt-interrupt.h
 * @brief Interrupt routing support for Arm virt drivers.
 */

#ifndef MINIOS_ARCH_ARM_COMMON_VIRT_INTERRUPT_H
#define MINIOS_ARCH_ARM_COMMON_VIRT_INTERRUPT_H

namespace XOS::MiniOS::Detail {

/**
 * @brief PL011 UART0 on Arm virt.
 */
constexpr unsigned kVirtConsoleInterrupt = 33;

/**
 * @brief Enables a level-triggered peripheral interrupt on boot CPU 0.
 * @param interrupt GIC interrupt ID from the virt board's device map.
 */
void EnableVirtInterrupt(unsigned interrupt) noexcept;

/**
 * @brief Masks a shared peripheral line before resetting a bus device.
 * @param interrupt GIC shared interrupt number, at least 32.
 */
void DisableVirtSharedInterrupt(unsigned interrupt) noexcept;

/**
 * @brief Enables this CPU's interrupt interface.
 * @return True when the CPU can receive interrupts.
 */
[[nodiscard]] bool InitializeVirtCpuInterface() noexcept;

/**
 * @brief Sends an SGI to a logical CPU.
 * @param interrupt Software interrupt ID between zero and fifteen.
 * @param cpu Destination logical CPU.
 */
void SendVirtSgi(unsigned interrupt, unsigned cpu) noexcept;

/**
 * @brief Reads the active interrupt token from the GIC CPU interface.
 * @return Acknowledge token containing an interrupt ID in the low ten bits.
 */
[[nodiscard]] unsigned BeginVirtInterrupt() noexcept;

/**
 * @brief Completes a GIC interrupt after its device deasserts its line.
 * @param token The value obtained from BeginVirtInterrupt().
 */
void EndVirtInterrupt(unsigned token) noexcept;

/**
 * @brief Dispatches the pending IRQ and deasserts its source.
 * @return Interrupt ID or a GIC spurious ID.
 */
[[nodiscard]] unsigned DispatchVirtInterrupt() noexcept;

/**
 * @brief Waits for the serial transmitter to finish its already queued bytes.
 */
void DrainVirtConsole() noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
