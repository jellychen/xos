/**
 * @file platform.cc
 * @brief RV64 virt serial port, primary PLIC context and per-hart one-shot clocks.
 */

#include "arch/platform.h"
#include "arch/alarm.h"
#include "arch/entry.h"
#include "arch/foreground.h"
#include "arch/foreground-clock.h"
#include "arch/riscv64/virt.h"
#include "drivers/mmio.h"
#include "drivers/platform-bus.h"
#include "drivers/uart16550.h"
#include "kernel/alarm.h"

namespace XOS::MiniOS::Detail {

namespace {

constexpr uintptr_t kThreshold = Virt::kPlic + 0x200000;
constexpr uintptr_t kClaim     = kThreshold + 4;
constexpr uintptr_t kTimer     = 1u << 7;
constexpr uintptr_t kExternal  = 1u << 11;

/**
 * @brief Locates the comparator associated with this hart.
 * @return Naturally aligned machine timer register.
 */
volatile uint64_t& Compare() noexcept {
    return *reinterpret_cast<volatile uint64_t*>(Virt::kCompare + 8 * Virt::Hart());
}

}  // namespace

/**
 * @brief Reads one byte from the UART register file.
 * @param index UART register offset.
 * @return Register contents.
 */
uint8_t ReadUartRegister(uint8_t index) noexcept {
    return *reinterpret_cast<volatile uint8_t*>(Virt::kUart + index);
}

/**
 * @brief Writes one byte to the UART.
 * @param index UART register offset.
 * @param value New register contents.
 */
void WriteUartRegister(uint8_t index, uint8_t value) noexcept {
    *reinterpret_cast<volatile uint8_t*>(Virt::kUart + index) = value;
}

/**
 * @brief Routes the console exclusively to the primary machine context.
 */
void InitializePlatform() noexcept {
    BindConsole(kUart16550Driver, {kPlatform16550, Virt::kUartIrq, Virt::kUart, 8, 2});
    Mmio32(Virt::kPlic + 4 * Virt::kUartIrq) = 1;
    Mmio32(Virt::kPlic + 0x2000)             = 1u << Virt::kUartIrq;
    Mmio32(kThreshold)                       = 0;
    asm volatile("fence iorw, iorw" ::: "memory");
}

/**
 * @brief Sends a raw console byte.
 * @param byte Value to transmit.
 */
void WriteConsoleByte(uint8_t byte) noexcept {
    WriteUart16550(byte);
}

/**
 * @brief Waits for the transmit shift register to become empty.
 */
void DrainConsoleOutput() noexcept {
    DrainUart16550();
}

/**
 * @brief Reads a raw console byte when available.
 * @return Received byte or minus one for an empty FIFO.
 */
int TryReadConsoleByte() noexcept {
    return TryReadUart16550();
}

/**
 * @brief Arms reception before the boot hart enters its idle wait.
 */
void ArmConsoleInterrupt() noexcept {
    SetUart16550ReceiveInterrupt(true);
    asm volatile("fence iorw, iorw; csrs mie, %0" : : "r"(kExternal) : "memory");
}

/**
 * @brief Schedules the next clock event relative to the shared timebase.
 * @param milliseconds Positive interval to schedule.
 * @return Milliseconds programmed.
 */
unsigned ArmKernelAlarm(unsigned milliseconds) noexcept {
    const auto ticks = (static_cast<uint64_t>(milliseconds) * Virt::Frequency() + 999) / 1000;
    Compare()        = BoardCounter() + ticks;
    asm volatile("fence iorw, iorw; csrs mie, %0" : : "r"(kTimer) : "memory");
    return milliseconds;
}

/**
 * @brief Masks the hart-local timer before reusing its comparator.
 */
void DisarmForegroundTimer() noexcept {
    asm volatile("csrc mie, %0" : : "r"(kTimer) : "memory");
    Compare() = UINT64_MAX;
}

/**
 * @brief Parks the current hart after a fatal platform error.
 */
[[noreturn]] void HaltCpu() noexcept {
    asm volatile("csrw mie, zero" ::: "memory");
    for (;;) {
        asm volatile("wfi");
    }
}

}  // namespace XOS::MiniOS::Detail

/**
 * @brief Acknowledges a possibly stale external notification without draining input.
 */
extern "C" void MiniOSRiscvExternal() noexcept {
    using namespace XOS::MiniOS::Detail;
    asm volatile("csrc mie, %0" : : "r"(kExternal) : "memory");
    const auto irq = Mmio32(kClaim);
    if (irq == Virt::kUartIrq) {
        DispatchConsole();
    }
    if (irq) {
        asm volatile("fence iorw, iorw" ::: "memory");
        Mmio32(kClaim) = irq;
    }
}

/**
 * @brief Completes any enabled machine interrupt while the kernel has global IRQs masked.
 */
extern "C" void MiniOSPlatformInterrupt() noexcept {
    using namespace XOS::MiniOS::Detail;
    uintptr_t pending;
    uintptr_t enabled;
    asm volatile("csrr %0, mip; csrr %1, mie" : "=r"(pending), "=r"(enabled));
    pending &= enabled;
    if (pending & kExternal) {
        MiniOSRiscvExternal();
    }
    if (pending & kTimer) {
        DisarmForegroundTimer();
        static_cast<void>(CompleteKernelAlarm());
    }
}

/**
 * @brief Uses individually enabled interrupts to wake WFI without nested machine traps.
 */
extern "C" void MiniOSWaitForInterrupt() noexcept {
    asm volatile("wfi" ::: "memory");
    MiniOSPlatformInterrupt();
}
