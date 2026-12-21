/**
 * @file uart16550.h
 * @brief 16550 console operations for PC, Malta and RISC-V virt.
 */

#ifndef MINIOS_DRIVERS_UART16550_H
#define MINIOS_DRIVERS_UART16550_H

#include "drivers/driver.h"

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
 * @brief Waits until the last byte leaves the transmit shift register.
 */
void DrainUart16550() noexcept;

/**
 * @brief Built-in serial driver for the early platform bus.
 */
extern const Driver kUart16550Driver;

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
