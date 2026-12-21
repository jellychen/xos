/**
 * @file uart16550.cc
 * @brief 16550 register programming shared by the PC and Malta consoles.
 */

#include "drivers/uart16550.h"

#include "drivers/platform-bus.h"

namespace XOS::MiniOS::Detail {

namespace {

/*
 * 16550 register indices before applying the board's bus stride.
 */
constexpr uint8_t kData            = 0;
constexpr uint8_t kInterruptEnable = 1;
constexpr uint8_t kFifoControl     = 2;
constexpr uint8_t kLineControl     = 3;
constexpr uint8_t kModemControl    = 4;
constexpr uint8_t kLineStatus      = 5;

/*
 * Status bits for a readable byte and an available transmit holding register.
 */
constexpr uint8_t kReceiveReady  = 1u << 0;
constexpr uint8_t kTransmitReady = 1u << 5;

}  // namespace

/**
 * @brief Programs the divisor latch, resets the FIFOs and enables the IRQ output gate.
 * @param divisor Board-specific divider for 115200 baud.
 */
static void InitializeUart16550(uint16_t divisor) noexcept {
    WriteUartRegister(kLineControl, 0x03);
    WriteUartRegister(kInterruptEnable, 0);
    WriteUartRegister(kLineControl, 0x83);
    WriteUartRegister(kData, static_cast<uint8_t>(divisor));
    WriteUartRegister(kInterruptEnable, static_cast<uint8_t>(divisor >> 8));
    WriteUartRegister(kLineControl, 0x03);
    WriteUartRegister(kFifoControl, 0x07);
    WriteUartRegister(kModemControl, 0x0b);
}

/**
 * @brief Sets the received-data interrupt enable bit.
 * @param enabled True while the kernel is waiting for console input.
 */
void SetUart16550ReceiveInterrupt(bool enabled) noexcept {
    WriteUartRegister(kInterruptEnable, enabled ? 1 : 0);
}

/**
 * @brief Reads exactly one byte when the UART advertises available input.
 * @return The raw byte, or -1 when the FIFO is empty.
 */
int TryReadUart16550() noexcept {
    if ((ReadUartRegister(kLineStatus) & kReceiveReady) == 0) {
        return -1;
    }

    return ReadUartRegister(kData);
}

/**
 * @brief Waits for both the holding register and the serial shifter to empty.
 */
void DrainUart16550() noexcept {
    constexpr uint8_t empty = 1u << 6;
    while (!(ReadUartRegister(kLineStatus) & empty)) {
    }
}

/**
 * @brief Transmits one byte without depending on interrupt delivery.
 * @param byte Byte to enqueue.
 */
void WriteUart16550(uint8_t byte) noexcept {
    /*
     * Boot and fault output use the same transmit path.
     */
    while ((ReadUartRegister(kLineStatus) & kTransmitReady) == 0) {
    }
    WriteUartRegister(kData, byte);
}

namespace {

/**
 * @brief Configures the board UART before the console is published.
 * @param device Board-provided mapping and baud rate divisor.
 * @return Success only for a usable divisor and register window.
 */
ProbeResult ProbeConsole(Device& device) noexcept {
    const auto& resource = device.Resource();
    if (!resource.config_ || resource.config_ > UINT16_MAX || resource.size_ < 8) {
        return ProbeResult::REJECT;
    }
    InitializeUart16550(static_cast<uint16_t>(resource.config_));
    return ProbeResult::BOUND;
}

/**
 * @brief Suppresses further RX interrupts until the consumer rearms reception.
 * @param device Bound board UART.
 */
void MaskConsole(Device&) noexcept {
    SetUart16550ReceiveInterrupt(false);
}

}  // namespace

/**
 * @brief Boot console callbacks shared by every board using this UART.
 */
constinit const Driver kUart16550Driver{
    "uart16550",
    kPlatform16550,
    ProbeConsole,
    MaskConsole,
    MaskConsole};

}  // namespace XOS::MiniOS::Detail
