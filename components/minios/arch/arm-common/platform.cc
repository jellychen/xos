/**
 * @file platform.cc
 * @brief PL011 and interrupt controller wiring for Arm Versatile and Arm virt.
 */

#include "compat/driver/platform.h"
#include "arch/platform.h"
#if defined(MINIOS_FOREGROUND_USER)
#include "arch/foreground.h"
#endif

#if defined(MINIOS_COMPACT_ARM)
#include "arch/armv6/adaptive-pages.h"
#endif
#include "arch/alarm.h"
#include "arch/entry.h"
#include "arch/arm-common/virt-interrupt.h"
#include "drivers/mmio.h"
#include "drivers/pl011.h"
#include "kernel/alarm.h"
#include "drivers/platform-bus.h"
#if defined(__aarch64__)
#include "arch/arm64/gic-v3.h"
#include "arch/arm64/smp.h"
#include "arch/arm64/virt-topology.h"
#include "kernel/console.h"
#endif
#if defined(MINIOS_HAS_POSIX)
#include "process/process.h"
#endif

namespace XOS::MiniOS::Detail {

namespace {

/*
 * PL011 input clock and scaled divisor for 115200 baud.
 */
constexpr uint32_t kUartClockHz = 24000000;
constexpr uint32_t kBaudDivisor = (kUartClockHz + 14400) / 28800;

#if defined(MINIOS_ARM_VERSATILE)

/*
 * VersatilePB UART0 is routed directly to interrupt line 12 on the primary PL190.
 */
constexpr uintptr_t kUartBase          = 0x101f1000;
constexpr uintptr_t kVicBase           = 0x10140000;
constexpr uint32_t  kUartInterruptMask = 1u << 12;

/*
 * Versatile timer 0 runs at 1 MHz on the primary VIC's IRQ 4.
 */
constexpr uintptr_t kTimerBase          = 0x101e2000;
constexpr uint32_t  kTimerInterruptMask = 1u << 4;
constexpr uint32_t  kTimerOneShot       = (1u << 5) | (1u << 1) | 1;
#else

/*
 * The first virt PL011 occupies SPI 1 (GIC interrupt ID 33).
 */
constexpr uintptr_t kUartBase       = 0x09000000;
constexpr uintptr_t kGicDistributor = 0x08000000;
constexpr uintptr_t kGicCpu         = 0x08010000;
#if !defined(__aarch64__)
constexpr unsigned kArm32VirtualTimerIrq = 27;
#endif
#endif

}  // namespace

/**
 * @brief Initializes the board UART and enables its interrupt at the controller.
 */
void InitializePlatform() noexcept {
#if defined(MINIOS_ARM_VERSATILE)
    constexpr unsigned uartIrq = 12;
#else
    constexpr unsigned uartIrq = kVirtConsoleInterrupt;
#endif
#if defined(MINIOS_COMPACT_ARM)
    InitializeAdaptivePages();
#endif
    BindConsole(kPl011Driver, {kPlatformPl011, uartIrq, kUartBase, 0x1000, kBaudDivisor});

#if defined(MINIOS_ARM_VERSATILE)
    Mmio32(kVicBase + 0x14)   = 0xffffffff;
    Mmio32(kVicBase + 0x0c)   = 0;
    Mmio32(kTimerBase + 0x08) = 0;
    Mmio32(kTimerBase + 0x0c) = 1;
    Mmio32(kVicBase + 0x10)   = kUartInterruptMask | kTimerInterruptMask;
#else
#if defined(__aarch64__)
    if (!InitializeCpuTopology()) {
        WriteText("MiniOS: CPU topology or boot RAM unavailable\n");
        HaltCpu();
    }
    if (HasVirtGicV3()) {
        if (!InitializeGicV3()) {
            WriteText("MiniOS: boot CPU interrupt interface unavailable\n");
            HaltCpu();
        }
        EnableVirtInterrupt(kVirtConsoleInterrupt);
        EnableVirtInterrupt(kWorkerInterrupt);
        return;
    }
#endif

    /*
     * Disable forwarding while assigning the level-triggered UART to CPU 0.
     */
    Mmio32(kGicDistributor)         = 0;
    Mmio32(kGicDistributor + 0x184) = 0xffffffff;
    Mmio32(kGicDistributor + 0x284) = 0xffffffff;
    Mmio32(kGicDistributor + 0x420) = 0xa0a0a0a0;
    Mmio32(kGicDistributor + 0xc08) = 0;
    static_cast<void>(InitializeVirtCpuInterface());
    EnableVirtInterrupt(kVirtConsoleInterrupt);
#if !defined(__aarch64__)
    asm volatile("mcr p15, 0, %0, c14, c3, 1; isb" : : "r"(0u) : "memory");
    EnableVirtInterrupt(kArm32VirtualTimerIrq);
#endif
    Mmio32(kGicDistributor) = 1;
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

#if !defined(__aarch64__)
/**
 * @brief Starts the SP804 or Cortex-A15 virtual comparator.
 * @param milliseconds Requested interval.
 * @return Milliseconds loaded into the timer.
 */
unsigned ArmKernelAlarm(unsigned milliseconds) noexcept {
#if defined(MINIOS_ARM_VERSATILE)
    constexpr unsigned limit    = UINT32_MAX / 1000;
    const unsigned     interval = milliseconds < limit ? milliseconds : limit;
    Mmio32(kTimerBase + 0x08)   = kTimerOneShot;
    Mmio32(kTimerBase)          = interval * 1000;
    Mmio32(kTimerBase + 0x08)   = kTimerOneShot | (1u << 7);
#else
    unsigned frequency;
    asm volatile("mrc p15, 0, %0, c14, c0, 0" : "=r"(frequency));
    const unsigned ticksPerMillisecond = (frequency + 999) / 1000;
    const unsigned limit               = INT32_MAX / ticksPerMillisecond;
    const unsigned interval            = milliseconds < limit ? milliseconds : limit;
    asm volatile("mcr p15, 0, %0, c14, c3, 0; mcr p15, 0, %1, c14, c3, 1; isb"
                 :
                 : "r"(interval * ticksPerMillisecond), "r"(1u)
                 : "memory");
#endif
    return interval;
}

/**
 * @brief Stops the ARM32 watchdog after foreground user execution finishes.
 */
void DisarmForegroundTimer() noexcept {
#if defined(MINIOS_ARM_VERSATILE)
    Mmio32(kTimerBase + 0x08) = 0;
    Mmio32(kTimerBase + 0x0c) = 1;
#else
    asm volatile("mcr p15, 0, %0, c14, c3, 1; isb" : : "r"(0u) : "memory");
#endif
}
#endif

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

/**
 * @brief Completes bounded serial transmissions for tcdrain and TCSADRAIN.
 */
void DrainConsoleOutput() noexcept {
    DrainPl011(kUartBase);
}

#if !defined(MINIOS_ARM_VERSATILE)

/**
 * @brief Routes an Arm virt IRQ to the boot CPU and enables its GIC entry.
 * @param interrupt GIC interrupt ID.
 */
void EnableVirtInterrupt(unsigned interrupt) noexcept {
    unsigned bootTarget = 1;
#if defined(__aarch64__)
    if (HasVirtGicV3()) {
        EnableGicV3Interrupt(interrupt);
        return;
    }
    bootTarget = CpuInterruptTarget(0);
#endif
    *reinterpret_cast<volatile uint8_t*>(kGicDistributor + 0x400 + interrupt) = 0xa0;
    if (interrupt >= 32) {
        *reinterpret_cast<volatile uint8_t*>(kGicDistributor + 0x800 + interrupt) = bootTarget;
    }
    Mmio32(kGicDistributor + 0x100 + (interrupt / 32) * 4) = 1u << (interrupt % 32);
}

/**
 * @brief Masks a shared peripheral line before resetting a bus device.
 * @param interrupt GIC shared interrupt number, at least 32.
 */
void DisableVirtSharedInterrupt(unsigned interrupt) noexcept {
    uintptr_t distributor = kGicDistributor;
#if defined(__aarch64__)
    if (HasVirtGicV3()) {
        distributor = VirtGicDistributor();
    }
#endif
    Mmio32(distributor + 0x180 + 4 * (interrupt / 32)) = 1u << (interrupt % 32);
    asm volatile("dsb sy" ::: "memory");
}

/**
 * @brief Enables this CPU's interrupt interface and discovers its legacy routing mask.
 * @return True when the interface is available.
 */
bool InitializeVirtCpuInterface() noexcept {
#if defined(__aarch64__)
    if (HasVirtGicV3()) {
        return InitializeGicV3Cpu();
    }
    SetCpuInterruptTarget(CpuIndex(), Mmio32(kGicDistributor + 0x800) & 0xff);
#endif
    Mmio32(kGicCpu + 0x04) = 0xff;
    Mmio32(kGicCpu)        = 1;
    return true;
}

/**
 * @brief Raises an interprocessor interrupt after publishing the associated memory writes.
 * @param interrupt Software interrupt number.
 * @param cpu Logical destination CPU.
 */
void SendVirtSgi(unsigned interrupt, unsigned cpu) noexcept {
#if defined(__aarch64__)
    if (HasVirtGicV3()) {
        SendGicV3Sgi(interrupt, cpu);
        return;
    }

    const unsigned targets = CpuInterruptTarget(cpu);
#else
    const unsigned targets = 1u << cpu;
#endif
    asm volatile("dsb ishst" ::: "memory");
    Mmio32(kGicDistributor + 0xf00) = (targets << 16) | interrupt;
}

/**
 * @brief Reads the GIC acknowledge register.
 * @return Complete interrupt token for matching end-of-interrupt.
 */
unsigned BeginVirtInterrupt() noexcept {
#if defined(__aarch64__)
    if (HasVirtGicV3()) {
        return BeginGicV3Interrupt();
    }
#endif
    return Mmio32(kGicCpu + 0x0c);
}

/**
 * @brief Writes the GIC end-of-interrupt record for a real interrupt.
 * @param token Complete interrupt token from BeginVirtInterrupt().
 */
void EndVirtInterrupt(unsigned token) noexcept {
#if defined(__aarch64__)
    if (HasVirtGicV3()) {
        EndGicV3Interrupt(token);
        return;
    }
#endif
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
        DispatchConsole();
    } else if (interrupt == 34) {
        DispatchCompatInterrupt(interrupt);
    }
#if defined(MINIOS_HAS_POSIX)
    HandleProcessInterrupt(interrupt);
#elif !defined(__aarch64__)
    if (interrupt == kArm32VirtualTimerIrq) {
        asm volatile("mcr p15, 0, %0, c14, c3, 1; isb" : : "r"(0u) : "memory");
        CompleteKernelAlarm();
    }
#endif
    EndVirtInterrupt(token);
    return interrupt;
}
#endif

}  // namespace XOS::MiniOS::Detail

#if defined(MINIOS_FOREGROUND_USER)
/**
 * @brief Acknowledges one ARM32 board interrupt and reports a watchdog expiration.
 * @return True when the timer expired.
 */
extern "C" bool MiniOSArmForegroundInterrupt() noexcept {
    using namespace XOS::MiniOS::Detail;

#if defined(MINIOS_ARM_VERSATILE)
    const uint32_t pending = Mmio32(kVicBase);
    if ((pending & kUartInterruptMask) != 0) {
        DispatchConsole();
    }
    const bool expired = (pending & kTimerInterruptMask) != 0;
    if (expired) {
        DisarmForegroundTimer();
    }
    return expired;
#else
    return DispatchVirtInterrupt() == kArm32VirtualTimerIrq;
#endif
}
#endif

/**
 * @brief Handles a board interrupt while the foreground kernel is idle.
 */
extern "C" void MiniOSPlatformInterrupt() noexcept {
    using namespace XOS::MiniOS::Detail;

#if defined(MINIOS_ARM_VERSATILE)
    if (MiniOSArmForegroundInterrupt()) {
        CompleteKernelAlarm();
    }
#else
    static_cast<void>(DispatchVirtInterrupt());
#endif
}
