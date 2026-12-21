/**
 * @file platform.cc
 * @brief PC serial I/O, legacy PIC configuration and interrupt descriptor setup.
 */

#include "arch/platform.h"
#include "arch/pc-common/usb-storage.h"

#include "arch/alarm.h"
#include "arch/entry.h"
#include "arch/foreground.h"
#include "drivers/uart16550.h"
#include "kernel/alarm.h"
#include "drivers/platform-bus.h"

extern "C" {

/**
 * @brief Enters the COM1 interrupt handler using the CPU's interrupt frame.
 */
void MiniOSX86SerialVector();

/**
 * @brief Enters the PIT interrupt handler using the CPU's interrupt frame.
 */
void MiniOSX86TimerVector();

/**
 * @brief Enters the fatal exception path for every other vector.
 */
void MiniOSX86FaultVector();

/**
 * @brief Handles a processor fault with a hardware error code pushed on the frame.
 */
void MiniOSPcFaultError();

/**
 * @brief Reports CR2 only for a page fault, independently of other error-code vectors.
 */
void MiniOSPcPageFault();

/**
 * @brief Handles a processor fault without a hardware error code.
 */
void MiniOSPcFaultNoError();

/**
 * @brief Enters the native syscall gate from user mode.
 */
void MiniOSPcUserVector();
}

namespace XOS::MiniOS::Detail {

namespace {

/*
 * COM1 and legacy 8259 PIC port addresses.
 */
constexpr uint16_t kCom1      = 0x3f8;
constexpr uint16_t kMasterPic = 0x20;
constexpr uint16_t kSlavePic  = 0xa0;

/*
 * The PIC is relocated past CPU exceptions. COM1 occupies master IRQ4.
 */
constexpr uint8_t kPicVectorBase     = 0x20;
constexpr uint8_t kCom1Irq           = 4;
constexpr uint8_t kSerialVector      = kPicVectorBase + kCom1Irq;
constexpr uint8_t kPicEndOfInterrupt = 0x20;
constexpr uint8_t kTimerVector       = kPicVectorBase;
constexpr uint8_t kConsoleOnlyMask   = static_cast<uint8_t>(~(1u << kCom1Irq));

/*
 * The PIT's channel zero drives IRQ0. Its 16-bit count holds about 54 milliseconds.
 */
constexpr uint16_t kPitCounter   = 0x40;
constexpr uint16_t kPitControl   = 0x43;
constexpr unsigned kPitFrequency = 1193182;

/*
 * IDT gate size and code selector match the execution mode selected by the boot shim.
 */
#if defined(__x86_64__)
constexpr unsigned kGateBytes    = 16;
constexpr uint8_t  kCodeSelector = 0x18;
#else
constexpr unsigned kGateBytes    = 8;
constexpr uint8_t  kCodeSelector = 0x08;
#endif
constexpr unsigned kVectorCount = 256;

/**
 * @brief Byte-packed memory operand consumed by LIDT in the current CPU mode.
 */
struct [[gnu::packed]] IdtPointer {
    /**
     * @brief Table length in bytes minus one.
     */
    uint16_t limit_;

    /**
     * @brief Linear address of the interrupt descriptor table.
     */
    uintptr_t base_;
};

/*
 * Interrupt gates in the exact hardware format, initially zeroed by the boot shim.
 */
alignas(16) constinit uint8_t g_idt[kVectorCount][kGateBytes]{};

/**
 * @brief Writes a byte to an x86 I/O port.
 * @param port Port number on the hardware bus.
 * @param value Byte to write.
 */
void WritePort(uint16_t port, uint8_t value) noexcept {
    asm volatile("outb %0, %1" : : "a"(value), "Nd"(port));
}

/**
 * @brief Reads an x86 I/O port.
 * @param port Port number on the hardware bus.
 * @return Byte read from the port.
 */
uint8_t ReadPort(uint16_t port) noexcept {
    uint8_t value;
    asm volatile("inb %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

/**
 * @brief Writes a PIC initialization word and allows a legacy bus cycle for settling.
 * @param port PIC command or data port.
 * @param value Initialization control byte.
 */
void WritePic(uint16_t port, uint8_t value) noexcept {
    WritePort(port, value);
    WritePort(0x80, 0);
}

/**
 * @brief Encodes a present interrupt gate.
 * @param vector IDT entry number.
 * @param entry Address of the assembly interrupt or fault entry.
 * @param attributes Present interrupt gate with the required caller privilege.
 * @param table Primary or secondary interrupt table.
 */
void SetGate(
    unsigned  vector,
    uintptr_t entry,
    uint8_t   attributes         = 0x8e,
    uint8_t (*table)[kGateBytes] = g_idt) noexcept {
    /*
     * Reserved fields and the high byte of the code selector stay zero.
     */
    auto& gate = table[vector];
    gate[0]    = static_cast<uint8_t>(entry);
    gate[1]    = static_cast<uint8_t>(entry >> 8);
    gate[2]    = kCodeSelector;
    gate[5]    = attributes;
    gate[6]    = static_cast<uint8_t>(entry >> 16);
    gate[7]    = static_cast<uint8_t>(entry >> 24);
#if defined(__x86_64__)
    gate[8]  = static_cast<uint8_t>(entry >> 32);
    gate[9]  = static_cast<uint8_t>(entry >> 40);
    gate[10] = static_cast<uint8_t>(entry >> 48);
    gate[11] = static_cast<uint8_t>(entry >> 56);
#endif
}

}  // namespace

extern "C" void MiniOSPcWorkerCall();
extern "C" void MiniOSPcWorkerFault();

/**
 * @brief Hands the worker page fault address to the scheduler with the completed slice.
 */
extern "C" void MiniOSPcWorkerPageFault();
extern "C" void MiniOSPcWorkerTimer();
extern "C" void MiniOSPcWorkerWake();
extern "C" void MiniOSPcSpurious();

alignas(16) static constinit uint8_t g_workerIdt[kVectorCount][kGateBytes]{};

/**
 * @brief Build the shared, read-only secondary CPU interrupt gates.
 */
void PrepareWorkerGates() noexcept {
    for (unsigned i = 0; i < kVectorCount; ++i) {
        SetGate(i, reinterpret_cast<uintptr_t>(MiniOSPcWorkerFault), 0x8e, g_workerIdt);
    }
    SetGate(14, reinterpret_cast<uintptr_t>(MiniOSPcWorkerPageFault), 0x8e, g_workerIdt);
    SetGate(0x80, reinterpret_cast<uintptr_t>(MiniOSPcWorkerCall), 0xee, g_workerIdt);
    SetGate(0x40, reinterpret_cast<uintptr_t>(MiniOSPcWorkerTimer), 0x8e, g_workerIdt);
    SetGate(0x41, reinterpret_cast<uintptr_t>(MiniOSPcWorkerWake), 0x8e, g_workerIdt);
    SetGate(0xff, reinterpret_cast<uintptr_t>(MiniOSPcSpurious), 0x8e, g_workerIdt);
}

/**
 * @brief Activate private task state and the secondary interrupt table.
 */
void InstallWorkerGates(uint8_t* gdt) noexcept {
    const IdtPointer local{63, reinterpret_cast<uintptr_t>(gdt)};
    const IdtPointer interrupts{sizeof(g_workerIdt) - 1, reinterpret_cast<uintptr_t>(g_workerIdt)};
    asm volatile("lgdt %0; lidt %1; ltr %w2"
                 :
                 : "m"(local), "m"(interrupts), "r"(uint16_t{0x30})
                 : "memory");
}

/**
 * @brief Reads the specified COM1 register.
 * @param index Logical 16550 register number.
 * @return Raw register byte.
 */
uint8_t ReadUartRegister(uint8_t index) noexcept {
    return ReadPort(kCom1 + index);
}

/**
 * @brief Writes the specified COM1 register.
 * @param index Logical 16550 register number.
 * @param value Raw register byte.
 */
void WriteUartRegister(uint8_t index, uint8_t value) noexcept {
    WritePort(kCom1 + index, value);
}

/**
 * @brief Installs console and timer gates and unmasks COM1 on the legacy PIC.
 */
void InitializePlatform() noexcept {
    /*
     * Install the fatal path before exposing the hardware interrupt gates.
     */
    for (unsigned vector = 0; vector < kVectorCount; ++vector) {
        SetGate(vector, reinterpret_cast<uintptr_t>(MiniOSX86FaultVector));
    }
    for (unsigned vector = 0; vector < 32; ++vector) {
        /*
         * These architectural exceptions push an error code before the saved IP and CS.
         */
        constexpr uint32_t errors =
            (1u << 8) | (0x1fu << 10) | (1u << 17) | (1u << 21) | (1u << 29) | (1u << 30);
        SetGate(
            vector,
            reinterpret_cast<uintptr_t>(
                (errors & (1u << vector)) != 0 ? MiniOSPcFaultError : MiniOSPcFaultNoError));
    }
    SetGate(14, reinterpret_cast<uintptr_t>(MiniOSPcPageFault));
    SetGate(0x80, reinterpret_cast<uintptr_t>(MiniOSPcUserVector), 0xee);
    SetGate(kSerialVector, reinterpret_cast<uintptr_t>(MiniOSX86SerialVector));
    SetGate(kTimerVector, reinterpret_cast<uintptr_t>(MiniOSX86TimerVector));

    /*
     * The descriptor itself can be discarded once LIDT has copied it.
     */
    const IdtPointer descriptor{sizeof(g_idt) - 1, reinterpret_cast<uintptr_t>(g_idt)};
    asm volatile("lidt %0" : : "m"(descriptor) : "memory");
    BindConsole(kUart16550Driver, {kPlatform16550, kCom1Irq, kCom1, 8, 1});

    /*
     * Start cascaded PIC initialization, relocate both PICs and select 8086 mode.
     */
    WritePic(kMasterPic, 0x11);
    WritePic(kSlavePic, 0x11);
    WritePic(kMasterPic + 1, kPicVectorBase);
    WritePic(kSlavePic + 1, kPicVectorBase + 8);
    WritePic(kMasterPic + 1, 1 << 2);
    WritePic(kSlavePic + 1, 2);
    WritePic(kMasterPic + 1, 1);
    WritePic(kSlavePic + 1, 1);
    WritePic(kMasterPic + 1, kConsoleOnlyMask);
    WritePic(kSlavePic + 1, 0xff);
}

/**
 * @brief Sends one raw byte through COM1.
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
 * @brief Attempts to read a raw byte from COM1.
 * @return The byte, or -1 when no data is available.
 */
int TryReadConsoleByte() noexcept {
    return TryReadUart16550();
}

/**
 * @brief Enables COM1 receive interrupts before the CPU goes idle.
 */
void ArmConsoleInterrupt() noexcept {
    SetUart16550ReceiveInterrupt(true);
}

/**
 * @brief Starts PIT channel zero in interrupt-on-terminal-count mode.
 * @param milliseconds Requested interval.
 * @return Milliseconds scheduled in this one-shot.
 */
unsigned ArmKernelAlarm(unsigned milliseconds) noexcept {
    constexpr unsigned limit    = UINT16_MAX * 1000u / kPitFrequency;
    const unsigned     interval = milliseconds < limit ? milliseconds : limit;
    const unsigned     ticks    = (interval * kPitFrequency + 999) / 1000;
    WritePort(kPitControl, 0x30);  // Channel zero, low/high byte, mode zero.
    WritePort(kPitCounter, static_cast<uint8_t>(ticks));
    WritePort(kPitCounter, static_cast<uint8_t>(ticks >> 8));
    WritePort(kMasterPic + 1, kConsoleOnlyMask & ~1u);
    return interval;
}

#if MINIOS_MODULE_usb_storage
/*
 * Foreground traps already mask CPU interrupts. Preserve the actual PIT budget
 * instead of granting a fresh timeslice on every storage request. A latched
 * interrupt from the old count is filtered by MiniOSPcCompleteTimer.
 */
uint16_t PauseUsbTimer() noexcept {
    if (ReadPort(kMasterPic + 1) & 1) {
        return 0;
    }
    WritePort(kPitControl, 0xc2);
    const auto status = ReadPort(kPitCounter);
    const auto low    = ReadPort(kPitCounter);
    const auto high   = ReadPort(kPitCounter);
    if (status & 0xc0) {
        return 0;
    }
    return low | (uint16_t{high} << 8);
}

void ResumeUsbTimer(uint16_t ticks) noexcept {
    if (ticks) {
        WritePort(kPitControl, 0x30);
        WritePort(kPitCounter, static_cast<uint8_t>(ticks));
        WritePort(kPitCounter, static_cast<uint8_t>(ticks >> 8));
    }
}
#endif

/**
 * @brief Restores the console-only IRQ mask after a foreground user process exits.
 */
void DisarmForegroundTimer() noexcept {
    WritePort(kMasterPic + 1, kConsoleOnlyMask);
}

/**
 * @brief Disables maskable interrupts and halts the CPU.
 */
[[noreturn]] void HaltCpu() noexcept {
    asm volatile("cli" ::: "memory");
    for (;;) {
        asm volatile("hlt" ::: "memory");
    }
}

}  // namespace XOS::MiniOS::Detail

/**
 * @brief Disables the UART source before acknowledging IRQ4 at the master PIC.
 */
extern "C" void MiniOSPlatformInterrupt() noexcept {
    using namespace XOS::MiniOS::Detail;

    DispatchConsole();
    WritePort(kMasterPic, kPicEndOfInterrupt);
}

/**
 * @brief Acknowledges IRQ0 and masks it when the programmed interval has elapsed.
 * @return True on expiration, false for a stale request.
 */
extern "C" bool MiniOSPcCompleteTimer() noexcept {
    using namespace XOS::MiniOS::Detail;

    /*
     * A PIC request latched before programming can arrive while the new output is low.
     */
    WritePort(kPitControl, 0xe2);  // Read back the status of channel zero.
    const bool expired = (ReadPort(kPitCounter) & 0x80) != 0;
    if (expired) {
        WritePort(kMasterPic + 1, kConsoleOnlyMask);
    }
    WritePort(kMasterPic, kPicEndOfInterrupt);
    return expired;
}

/**
 * @brief Completes the foreground kernel alarm when the PIT reaches terminal count.
 */
extern "C" void MiniOSX86TimerInterrupt() noexcept {
    if (MiniOSPcCompleteTimer()) {
        XOS::MiniOS::Detail::CompleteKernelAlarm();
    }
}
