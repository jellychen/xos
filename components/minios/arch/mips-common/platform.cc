/**
 * @file platform.cc
 * @brief Malta CBUS UART access over the uncached, native-endian MMIO bus.
 */

#include "arch/platform.h"

#include "arch/entry.h"
#include "drivers/mmio.h"
#include "drivers/uart16550.h"

namespace XOS::MiniOS::Detail {
namespace {

// The FPGA exposes eight 16550 registers at eight-byte intervals in MIPS kseg1.
constexpr uintptr_t kUartBase       = 0xbf000900;
constexpr uintptr_t kRegisterStride = 8;

// QEMU's Malta FPGA UART uses a 230400-baud base clock.
constexpr uint16_t kBaudDivisor = 2;

}  // namespace

/**
 * @brief Reads the low eight bits of a native-endian CBUS UART register.
 * @param index Logical 16550 register number.
 * @return Current register value.
 */
uint8_t ReadUartRegister(uint8_t index) noexcept {
    return static_cast<uint8_t>(Mmio32(kUartBase + index * kRegisterStride));
}

/**
 * @brief Writes an eight-bit value via the CBUS UART's 32-bit MMIO path.
 * @param index Logical 16550 register number.
 * @param value New register value.
 */
void WriteUartRegister(uint8_t index, uint8_t value) noexcept {
    Mmio32(kUartBase + index * kRegisterStride) = value;
}

/**
 * @brief Configures the Malta FPGA console. Its interrupt goes directly to the CPU.
 */
void InitializePlatform() noexcept {
    InitializeUart16550(kBaudDivisor);
}

/**
 * @brief Transmits a byte using the Malta CBUS UART.
 * @param byte Value to send.
 */
void WriteConsoleByte(uint8_t byte) noexcept {
    WriteUart16550(byte);
}

/**
 * @brief Attempts to read a raw byte from the Malta CBUS UART.
 * @return The byte, or -1 if there is no input.
 */
int TryReadConsoleByte() noexcept {
    return TryReadUart16550();
}

/**
 * @brief Enables the FPGA UART's receive interrupt.
 */
void ArmConsoleInterrupt() noexcept {
    SetUart16550ReceiveInterrupt(true);
}

/**
 * @brief Masks CPU interrupts and leaves the CPU in its idle state.
 */
[[noreturn]] void HaltCpu() noexcept {
    asm volatile("di; ehb" ::: "memory");
    for (;;) {
        asm volatile("wait" ::: "memory");
    }
}

}  // namespace XOS::MiniOS::Detail

/**
 * @brief Deasserts the FPGA UART interrupt at its source.
 */
extern "C" void MiniOSConsoleInterrupt() noexcept {
    XOS::MiniOS::Detail::SetUart16550ReceiveInterrupt(false);
}
