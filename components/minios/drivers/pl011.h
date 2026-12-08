/**
 * @file pl011.h
 * @brief PL011 console operations shared by the Arm boards.
 */

#ifndef MINIOS_DRIVERS_PL011_H
#define MINIOS_DRIVERS_PL011_H

#include <stdint.h>

namespace XOS::MiniOS::Detail {

/**
 * @brief Configures a PL011 UART for 115200 baud, 8N1 and FIFO operation.
 * @param base MMIO address of the UART.
 * @param divisor UART clock divided by 28,800, rounded to the nearest integer.
 */
void InitializePl011(uintptr_t base, uint32_t divisor) noexcept;

/**
 * @brief Selects whether receive and receive-timeout interrupts can assert the UART line.
 * @param base MMIO address of the UART.
 * @param enabled True to arm receive interrupts.
 */
void SetPl011ReceiveInterrupt(uintptr_t base, bool enabled) noexcept;

/**
 * @brief Reads an available PL011 byte.
 * @param base MMIO address of the UART.
 * @return The byte, or -1 when the receive FIFO is empty.
 */
[[nodiscard]] int TryReadPl011(uintptr_t base) noexcept;

/**
 * @brief Writes a byte to the PL011 once the transmit FIFO has space.
 * @param base MMIO address of the UART.
 * @param byte Byte to transmit.
 */
void WritePl011(uintptr_t base, uint8_t byte) noexcept;

/**
 * @brief Checks the receive FIFO without consuming a byte.
 * @param base UART register base.
 * @return True when input can be read immediately.
 */
[[nodiscard]] bool Pl011Readable(uintptr_t base) noexcept;

/**
 * @brief Waits for the finite transmit FIFO and shift register to drain.
 * @param base UART register base.
 */
void DrainPl011(uintptr_t base) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
