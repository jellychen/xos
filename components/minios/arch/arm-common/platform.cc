/**
 * @file platform.cc
 * @brief PL011 and interrupt controller wiring for Arm Versatile and Arm virt.
 */

#include "arch/platform.h"

#include "arch/entry.h"
#include "arch/arm-common/virt-interrupt.h"
#include "drivers/mmio.h"
#include "drivers/pl011.h"
#if defined(MINIOS_HAS_POSIX)
#include "process/process.h"
#endif

namespace XOS::MiniOS::Detail {
namespace {

// PL011 input clock and scaled divisor for 115200 baud.
constexpr uint32_t kUartClockHz = 24000000;
constexpr uint32_t kBaudDivisor = (kUartClockHz + 14400) / 28800;

#if defined(MINIOS_ARM_VERSATILE)
// VersatilePB UART0 is routed directly to interrupt line 12 on the primary PL190.
constexpr uintptr_t kUartBase          = 0x101f1000;
constexpr uintptr_t kVicBase           = 0x10140000;
constexpr uint32_t  kUartInterruptMask = 1u << 12;
#else
// The first virt PL011 occupies SPI 1 (GIC interrupt ID 33).
constexpr uintptr_t kUartBase       = 0x09000000;
constexpr uintptr_t kGicDistributor = 0x08000000;
constexpr uintptr_t kGicCpu         = 0x08010000;
#endif

}  // namespace

/**
 * @brief Initializes the board UART and enables its interrupt at the controller.
 */
void InitializePlatform() noexcept {
    InitializePl011(kUartBase, kBaudDivisor);

#if defined(MINIOS_ARM_VERSATILE)
    Mmio32(kVicBase + 0x14) = 0xffffffff;
    Mmio32(kVicBase + 0x0c) = 0;
    Mmio32(kVicBase + 0x10) = kUartInterruptMask;
#else
    // Disable forwarding while assigning the level-triggered UART to CPU 0.
    Mmio32(kGicDistributor)         = 0;
    Mmio32(kGicDistributor + 0x184) = 0xffffffff;
    Mmio32(kGicDistributor + 0x284) = 0xffffffff;
    Mmio32(kGicDistributor + 0x420) = 0xa0a0a0a0;
    Mmio32(kGicDistributor + 0x820) = 0x01010101;
    Mmio32(kGicDistributor + 0xc08) = 0;
    Mmio32(kGicDistributor + 0x104) = 1u << (kVirtConsoleInterrupt % 32);
    Mmio32(kGicCpu + 0x04)          = 0xff;
    Mmio32(kGicCpu)                 = 1;
    Mmio32(kGicDistributor)         = 1;
#endif
}

/**
 * @brief Sends a raw byte to the board PL011.
 * @param byte Value to send.
 */
void WriteConsoleByte(uint8_t byte) noexcept {
    WritePl011(kUartBase, byte);
}

/**
 * @brief Attempts to consume one raw byte from the PL011 receive FIFO.
 * @return The byte, or -1 when the FIFO is empty.
 */
int TryReadConsoleByte() noexcept {
    return TryReadPl011(kUartBase);
}

/**
 * @brief Enables PL011 receive IRQs before the CPU enters the interrupt wait.
 */
void ArmConsoleInterrupt() noexcept {
    SetPl011ReceiveInterrupt(kUartBase, true);
}

/**
 * @brief Masks exceptions and leaves the CPU in its architectural sleep state.
 */
[[noreturn]] void HaltCpu() noexcept {
#if defined(__aarch64__)
    asm volatile("msr daifset, #15" ::: "memory");
#else
    asm volatile("cpsid if" ::: "memory");
#endif
    for (;;) {
#if defined(MINIOS_ARM_VERSATILE)
        asm volatile("mcr p15, 0, %0, c7, c0, 4" : : "r"(0) : "memory");
#else
        asm volatile("wfi" ::: "memory");
#endif
    }
}

#if !defined(MINIOS_ARM_VERSATILE)

/**
 * @brief Completes bounded serial transmissions for tcdrain and TCSADRAIN.
 */
void DrainVirtConsole() noexcept {
    DrainPl011(kUartBase);
}

/**
 * @brief Routes an Arm virt IRQ to the boot CPU and enables its GIC entry.
 * @param interrupt GIC interrupt ID.
 */
void EnableVirtInterrupt(unsigned interrupt) noexcept {
    *reinterpret_cast<volatile uint8_t*>(kGicDistributor + 0x400 + interrupt) = 0xa0;
    if (interrupt >= 32) {
        *reinterpret_cast<volatile uint8_t*>(kGicDistributor + 0x800 + interrupt) = 1;
    }
    Mmio32(kGicDistributor + 0x100 + (interrupt / 32) * 4) = 1u << (interrupt % 32);
}

/**
 * @brief Reads the GIC acknowledge register.
 * @return Complete interrupt token for matching end-of-interrupt.
 */
unsigned BeginVirtInterrupt() noexcept {
    return Mmio32(kGicCpu + 0x0c);
}

/**
 * @brief Writes the GIC end-of-interrupt record for a real interrupt.
 * @param token Complete interrupt token from BeginVirtInterrupt().
 */
void EndVirtInterrupt(unsigned token) noexcept {
    if ((token & 0x3ff) < 1020) {
        asm volatile("dsb sy" ::: "memory");
        Mmio32(kGicCpu + 0x10) = token;
    }
}

/**
 * @brief Handles the active source before completing the GIC handshake.
 * @return ID of the handled source, or a spurious ID.
 */
unsigned DispatchVirtInterrupt() noexcept {
    const unsigned token     = BeginVirtInterrupt();
    const unsigned interrupt = token & 0x3ff;
    if (interrupt == kVirtConsoleInterrupt) {
        SetPl011ReceiveInterrupt(kUartBase, false);
    }
#if defined(MINIOS_HAS_POSIX)
    HandleProcessInterrupt(interrupt);
#endif
    EndVirtInterrupt(token);
    return interrupt;
}
#endif

}  // namespace XOS::MiniOS::Detail

/**
 * @brief Deasserts the UART interrupt before completing controller acknowledgement.
 */
extern "C" void MiniOSConsoleInterrupt() noexcept {
    using namespace XOS::MiniOS::Detail;

#if defined(MINIOS_ARM_VERSATILE)
    // PL190's non-vectored IRQ follows the level of the enabled source.
    SetPl011ReceiveInterrupt(kUartBase, false);
#else
    static_cast<void>(DispatchVirtInterrupt());
#endif
}
