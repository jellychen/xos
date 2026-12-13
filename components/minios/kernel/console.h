/**
 * @file console.h
 * @brief Text and byte I/O for the kernel serial console.
 */

#ifndef MINIOS_KERNEL_CONSOLE_H
#define MINIOS_KERNEL_CONSOLE_H

#include <stdint.h>

namespace XOS::MiniOS::Detail {

/**
 * @brief Receives one byte, allowing the CPU to sleep while the UART is empty.
 * @return The byte read from the hardware receive FIFO.
 */
[[nodiscard]] uint8_t ReadByte() noexcept;

/**
 * @brief Tests the UART without losing the next byte to a readiness check.
 */
[[nodiscard]] bool HasConsoleByte() noexcept;

/**
 * @brief Writes a console character, expanding LF to CRLF.
 * @param character Character to transmit.
 */
void WriteCharacter(char character) noexcept;

/**
 * @brief Writes a NUL-terminated string to the console.
 * @param text Borrowed text, valid through the call.
 */
void WriteText(const char* text) noexcept;

/**
 * @brief Writes an unsigned 32-bit value in decimal.
 * @param value Value to display.
 */
void WriteNumber(uint32_t value) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
