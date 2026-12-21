/**
 * @file platform.cc
 * @brief Malta CBUS UART access over the uncached, native-endian MMIO bus.
 */

#include "arch/platform.h"

#include "arch/alarm.h"
#include "arch/entry.h"
#include "arch/foreground.h"
#include "arch/foreground-clock.h"
#include "drivers/mmio.h"
#include "drivers/uart16550.h"
#include "kernel/alarm.h"
#include "drivers/platform-bus.h"

namespace XOS::MiniOS::Detail {

namespace {

/*
 * The FPGA exposes eight 16550 registers at eight-byte intervals in MIPS kseg1.
 */
constexpr uintptr_t kUartBase       = 0xbf000900;
constexpr uintptr_t kRegisterStride = 8;

/*
 * QEMU's Malta FPGA UART uses a 230400-baud base clock.
 */
constexpr uint16_t kBaudDivisor = 2;

/*
 * QEMU Malta supplies a 320 MHz reference and the 24Kf Count clock divides it by two.
 */
constexpr uint32_t kTicksPerMillisecond = 160000;
constexpr uint32_t kTimerPending        = 1u << 30;
constexpr uint32_t kTimerMask           = 1u << 15;
constexpr uint32_t kConsolePending      = 1u << 12;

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
    BindConsole(
        kUart16550Driver, {kPlatform16550, 4, kUartBase, 8 * kRegisterStride, kBaudDivisor});
}

/**
 * @brief Transmits a byte using the Malta CBUS UART.
 * @param byte Value to send.
 */
void WriteConsoleByte(uint8_t byte) noexcept {
    WriteUart16550(byte);
}

/**
 * @brief Waits until the physical serial port has transmitted all queued bytes.
 */
void DrainConsoleOutput() noexcept {
    DrainUart16550();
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
 * @brief Uses the same 24Kf Count rate for timestamps and one-shot interrupts.
 * @return Native counter ticks per second.
 */
uint32_t StartBoardCounter() noexcept {
    return kTicksPerMillisecond * 1000;
}

/**
 * @brief Arms the CP0 Count/Compare interrupt for the requested interval.
 * @param milliseconds Requested interval.
 * @return Milliseconds loaded into the comparator.
 */
unsigned ArmKernelAlarm(unsigned milliseconds) noexcept {
    constexpr unsigned limit    = INT32_MAX / kTicksPerMillisecond;
    const unsigned     interval = milliseconds < limit ? milliseconds : limit;
    const uint32_t     ticks    = interval * kTicksPerMillisecond;
    for (;;) {
        uint32_t count;
        uint32_t status;
        asm volatile("mfc0 %0, $9; mfc0 %1, $12" : "=r"(count), "=r"(status));
        asm volatile("mtc0 %0, $11; mtc0 %1, $12; ehb"
                     :
                     : "r"(count + ticks), "r"(status | kTimerMask)
                     : "memory");

        /*
         * A vCPU can be descheduled between reading Count and writing Compare.
         * If the match was missed, waiting for a full counter wrap would stall
         * both preemption and idle wakeups. Preserve an already pending IRQ.
         */
        uint32_t now;
        asm volatile("mfc0 %0, $9" : "=r"(now));
        if (!ticks || now - count < ticks) {
            return interval;
        }
        uint32_t cause;
        asm volatile("mfc0 %0, $13" : "=r"(cause));
        if (cause & kTimerPending) {
            return interval;
        }
    }
}

/**
 * @brief Masks and clears the CP0 watchdog interrupt.
 */
void DisarmForegroundTimer() noexcept {
    uint32_t status;
    asm volatile("mfc0 %0, $12" : "=r"(status));
    asm volatile("mtc0 %0, $12; mtc0 $zero, $11; ehb" : : "r"(status & ~kTimerMask) : "memory");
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
 * @brief Acknowledges the timer and console interrupt sources.
 * @return True when the timer expired.
 */
extern "C" bool MiniOSMipsForegroundInterrupt() noexcept {
    using namespace XOS::MiniOS::Detail;

    uint32_t pending;
    asm volatile("mfc0 %0, $13" : "=r"(pending));
    if ((pending & kConsolePending) != 0) {
        DispatchConsole();
    }
    const bool expired = (pending & kTimerPending) != 0;
    if (expired) {
        DisarmForegroundTimer();
    }
    return expired;
}

/**
 * @brief Completes the kernel's alarm after servicing the Malta interrupt sources.
 */
extern "C" void MiniOSPlatformInterrupt() noexcept {
    if (MiniOSMipsForegroundInterrupt()) {
        XOS::MiniOS::Detail::CompleteKernelAlarm();
    }
}
