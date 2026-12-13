/**
 * @file pl011.cc
 * @brief PL011 FIFO, line control and interrupt mask programming.
 */

#include "drivers/pl011.h"

#include "drivers/platform-bus.h"

#include "drivers/mmio.h"

namespace XOS::MiniOS::Detail {

namespace {

/*
 * PL011 register offsets in bytes.
 */
constexpr uintptr_t kData              = 0x00;
constexpr uintptr_t kFlags             = 0x18;
constexpr uintptr_t kIntegerDivisor    = 0x24;
constexpr uintptr_t kFractionalDivisor = 0x28;
constexpr uintptr_t kLineControl       = 0x2c;
constexpr uintptr_t kControl           = 0x30;
constexpr uintptr_t kFifoLevels        = 0x34;
constexpr uintptr_t kInterruptMask     = 0x38;
constexpr uintptr_t kInterruptClear    = 0x44;

/*
 * Flag bits and the interrupt mask for data arrival, including short FIFO bursts.
 */
constexpr uint32_t kReceiveEmpty      = 1u << 4;
constexpr uint32_t kTransmitBusy      = 1u << 3;
constexpr uint32_t kTransmitFull      = 1u << 5;
constexpr uint32_t kReceiveInterrupts = (1u << 4) | (1u << 6);

}  // namespace

/**
 * @brief Programs the baud rate while the UART is disabled, then enables both FIFOs.
 * @param base PL011 MMIO base address.
 * @param divisor Rounded baud divisor in units of 1/64.
 */
static void InitializePl011(uintptr_t base, uint32_t divisor) noexcept {
    Mmio32(base + kControl)        = 0;
    Mmio32(base + kInterruptMask)  = 0;
    Mmio32(base + kInterruptClear) = 0x7ff;

    Mmio32(base + kIntegerDivisor)    = divisor / 64;
    Mmio32(base + kFractionalDivisor) = divisor % 64;
    Mmio32(base + kLineControl)       = 0x70;
    Mmio32(base + kFifoLevels)        = 0;
    Mmio32(base + kControl)           = 0x301;
}

/**
 * @brief Sets the receive-related PL011 interrupt mask bits.
 * @param base PL011 MMIO base address.
 * @param enabled True while the kernel is waiting for input.
 */
void SetPl011ReceiveInterrupt(uintptr_t base, bool enabled) noexcept {
    Mmio32(base + kInterruptMask) = enabled ? kReceiveInterrupts : 0;
}

/**
 * @brief Reads one byte only if the hardware FIFO contains data.
 * @param base PL011 MMIO base address.
 * @return The unsigned byte value, or -1 when there is no data.
 */
int TryReadPl011(uintptr_t base) noexcept {
    if (!Pl011Readable(base)) {
        return -1;
    }

    return static_cast<uint8_t>(Mmio32(base + kData));
}

/**
 * @brief Writes one byte after the transmitter has space.
 * @param base PL011 MMIO base address.
 * @param byte Byte to enqueue.
 */
void WritePl011(uintptr_t base, uint8_t byte) noexcept {
    /*
     * The boot console can transmit before interrupts are initialized.
     */
    while ((Mmio32(base + kFlags) & kTransmitFull) != 0) {
    }
    Mmio32(base + kData) = byte;
}

/**
 * @brief Checks the UART receive-empty flag without touching the data register.
 * @param base PL011 register base.
 * @return True when the FIFO contains at least one byte.
 */
bool Pl011Readable(uintptr_t base) noexcept {
    return (Mmio32(base + kFlags) & kReceiveEmpty) == 0;
}

/**
 * @brief Waits for the last serial bit to leave the hardware before changing settings.
 * @param base UART register base.
 */
void DrainPl011(uintptr_t base) noexcept {
    while ((Mmio32(base + kFlags) & kTransmitBusy) != 0) {
    }
}

namespace {

/**
 * @brief Configures the board UART before the console is published.
 * @param device Board-provided mapping and baud rate divisor.
 * @return Success only for a usable divisor and register window.
 */
ProbeResult ProbeConsole(Device& device) noexcept {
    const auto& resource = device.Resource();
    if (!resource.config_ || resource.config_ > UINT16_MAX || resource.size_ < 0x48) {
        return ProbeResult::REJECT;
    }
    InitializePl011(resource.base_, resource.config_);
    return ProbeResult::BOUND;
}

/**
 * @brief Suppresses further RX interrupts until the consumer rearms reception.
 * @param device Bound board UART.
 */
void MaskConsole(Device& device) noexcept {
    SetPl011ReceiveInterrupt(device.Resource().base_, false);
}

}  // namespace

/**
 * @brief Boot console callbacks shared by every board using this UART.
 */
constinit const Driver kPl011Driver{
    "pl011",
    kPlatformPl011,
    ProbeConsole,
    MaskConsole,
    MaskConsole};

}  // namespace XOS::MiniOS::Detail
