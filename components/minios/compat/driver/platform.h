/**
 * @file platform.h
 * @brief Kernel entry points for statically linked compatibility platform drivers.
 */

#ifndef MINIOS_COMPAT_DRIVER_PLATFORM_H
#define MINIOS_COMPAT_DRIVER_PLATFORM_H

namespace XOS::MiniOS::Detail {

/**
 * @brief Registers built-in drivers and enumerates trusted board resources on CPU 0.
 */
void InitializeCompatDrivers() noexcept;

/**
 * @brief Supplies stable platform devices from the selected board.
 */
void InitializeCompatBoard() noexcept;

/**
 * @brief Processes pending PCI events at a serialized console safe point.
 */
void PollCompatBoard() noexcept;

/**
 * @brief Routes a board-approved interrupt to a bound platform device.
 * @param irq Dedicated interrupt number.
 */
void DispatchCompatInterrupt(unsigned irq) noexcept;

/**
 * @brief Enables or masks an interrupt owned by the board bridge.
 * @param irq Dedicated interrupt number.
 * @param enable Whether to start delivery.
 * @return False for a line outside the board's allowed set.
 */
bool RouteCompatInterrupt(unsigned irq, bool enable) noexcept;

/**
 * @brief Displays registration and binding state for each built-in driver.
 */
void ListCompatDrivers() noexcept;

/**
 * @brief Changes registration of a built-in descriptor or retries deferred probes.
 * @param operation Kernel shell operation.
 * @param name Exact descriptor name, empty for retry.
 * @return True if the operation succeeded.
 */
bool ControlCompatDriver(const char* operation, const char* name) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
