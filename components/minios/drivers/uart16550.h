/**
 * @file uart16550.h
 * @brief 16550 console operations for PC and Malta.
 */

#ifndef MINIOS_DRIVERS_UART16550_H
#define MINIOS_DRIVERS_UART16550_H

#include <stdint.h>

namespace XOS::MiniOS::Detail {

/**
 * @brief Reads a UART register using the platform bus.
 * @param index Logical 16550 register number.
 * @return Raw register value.
 */
[[nodiscard]] uint8_t ReadUartRegister(uint8_t index) noexcept;

/**
 * @brief Writes a UART register using the platform bus.
 * @param index Logical 16550 register number.
 * @param value Value to write.
 */
void WriteUartRegister(uint8_t index, uint8_t value) noexcept;

/**
 * @brief Configures the UART for 115200 baud, 8N1 and FIFO operation.
 * @param divisor Board clock divided by 16 times the baud rate.
 */
void InitializeUart16550(uint16_t divisor) noexcept;

/**
 * @brief Selects whether available data can assert the UART interrupt line.
 * @param enabled True to arm receive interrupts.
 */
void SetUart16550ReceiveInterrupt(bool enabled) noexcept;

/**
 * @brief Reads an available 16550 byte.
 * @return The byte, or -1 if the receive FIFO is empty.
 */
[[nodiscard]] int TryReadUart16550() noexcept;

/**
 * @brief Writes a byte to the 16550 once the transmitter has space.
 * @param byte Byte to transmit.
 */
void WriteUart16550(uint8_t byte) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
