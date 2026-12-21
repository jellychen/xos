/**
 * @file platform.h
 * @brief Platform operations required by the shared kernel.
 */

#ifndef MINIOS_ARCH_PLATFORM_H
#define MINIOS_ARCH_PLATFORM_H

#include <stdint.h>

namespace XOS::MiniOS::Detail {

/**
 * @brief Configures the board interrupt controller and console with CPU IRQs masked.
 */
void InitializePlatform() noexcept;

/**
 * @brief Writes a raw byte to the console, waiting for transmit space.
 * @param byte Value to transmit.
 */
void WriteConsoleByte(uint8_t byte) noexcept;

/**
 * @brief Attempts to read one byte with CPU IRQs masked.
 * @return The received byte, or -1 if none is available.
 */
[[nodiscard]] int TryReadConsoleByte() noexcept;

/**
 * @brief Waits until the serial transmitter and its FIFO are both idle.
 */
void DrainConsoleOutput() noexcept;

/**
 * @brief Arms the UART to wake the CPU when input arrives.
 */
void ArmConsoleInterrupt() noexcept;

/**
 * @brief Stops the boot CPU with interrupts masked.
 */
[[noreturn]] void HaltCpu() noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
