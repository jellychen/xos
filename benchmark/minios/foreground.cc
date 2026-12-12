/**
 * @file foreground.cc
 * @brief Checks hardware user isolation and fault recovery through native ELF entry points.
 */

#include "arch/foreground.h"
#include "abi/file.h"
#include "abi/poll.h"
#include "user/foreground-call.h"

namespace {

using namespace XOS::MiniOS::Abi;
using XOS::MiniOS::User::InvokeForeground;

#if defined(MINIOS_PROBE_CHECKS)
constinit volatile uint32_t g_zero;
constinit volatile uint32_t g_initial = 42;
#endif
#if defined(MINIOS_PROBE_NOEXEC)
#if defined(__thumb__)
[[gnu::section(".data.probe")]] constinit volatile uint16_t g_instruction = 0x4770;  // bx lr
#elif defined(__arm__)
[[gnu::section(".data.probe")]] constinit volatile uint32_t g_instruction = 0xe12fff1e;  // bx lr
#else
[[gnu::section(".data.probe")]] constinit volatile uint8_t g_instruction = 0xc3;  // ret
#endif
#endif

/**
 * @brief Exits through the native foreground gate.
 * @param status Status to report to the kernel shell.
 */
[[maybe_unused, noreturn]] void Exit(unsigned status) noexcept {
    InvokeForeground(Syscall::EXIT_PROCESS, status, 0, 0);
    __builtin_unreachable();
}

}  // namespace

/**
 * @brief Exercises one loader, syscall or isolation condition in user mode.
 */
extern "C" [[noreturn]] void _start() noexcept {
#if defined(MINIOS_PROBE_CHECKS)
    using namespace XOS::MiniOS::Detail;
    static constexpr char report[] = "foreground: data, zero fill and syscall validation OK\n";
    constexpr uintptr_t   guard =
        kForegroundBase + (kForegroundStackFirstPage - 1) * kForegroundPageBytes;
    constexpr uintptr_t top     = kForegroundBase + kForegroundPageCount * kForegroundPageBytes;
    const uintptr_t     address = reinterpret_cast<uintptr_t>(report);
    if (g_zero != 0 || g_initial != 42 ||
        InvokeForeground(Syscall::WRITE, 1, MINIOS_PROBE_KERNEL, 1) != -kFault ||
        InvokeForeground(Syscall::WRITE, 1, guard, 1) != -kFault ||
        InvokeForeground(Syscall::WRITE, 1, top - 1, 2) != -kFault ||
        InvokeForeground(Syscall::WRITE, 1, address, UINTPTR_MAX) != -kFault ||
        InvokeForeground(Syscall::WRITE, 0, address, 1) != -kBadDescriptor ||
        InvokeForeground(static_cast<Syscall>(255), 0, 0, 0) != -kNotImplemented) {
        Exit(9);
    }
    const auto rom  = reinterpret_cast<uintptr_t>("/bin/shared-data");
    const auto path = reinterpret_cast<uintptr_t>("/probe");
    char       bytes[32]{};
    const auto buffer = reinterpret_cast<uintptr_t>(bytes);
    if (InvokeForeground(Syscall::OPEN, guard, 0, 0) != -kFault ||
        InvokeForeground(Syscall::OPEN, rom, kWriteOnly, 0) != -kReadOnlyFs ||
        InvokeForeground(Syscall::OPEN, rom, kReadOnly, 0) != 3 ||
        InvokeForeground(Syscall::READ, 3, address, 1) != -kFault ||
        InvokeForeground(Syscall::READ, 3, buffer, 8) != 8 || bytes[0] != 'r' || bytes[7] != 'y' ||
        InvokeForeground(Syscall::DUP2, 3, 1023, 0) != 1023 ||
        InvokeForeground(Syscall::CLOSE, 3, 0, 0) ||
        InvokeForeground(Syscall::READ, 1023, buffer, 2) != 2 || bytes[0] != ' ' ||
        bytes[1] != 's') {
        Exit(10);
    }
    if (InvokeForeground(Syscall::OPEN, path, kReadWrite | kCreate | kExclusive, 0600) != 3 ||
        InvokeForeground(Syscall::WRITE, 3, address, 4) != 4 ||
        InvokeForeground(Syscall::DUP, 3, 0, 0) != 4 ||
        InvokeForeground(Syscall::UNLINK, path, 0, 0) ||
        InvokeForeground(Syscall::OPEN, path, kReadOnly, 0) != -kNoEntry ||
        InvokeForeground(Syscall::LSEEK, 4, 0, 0) != 0 ||
        InvokeForeground(Syscall::READ, 3, buffer, 16) != 4 || bytes[0] != 'f' || bytes[3] != 'e' ||
        InvokeForeground(Syscall::READ, 4, buffer, 1) != 0) {
        Exit(11);
    }
    PollEntry entries[] = {
        {  -1,  kPollRead, 99},
        {   1, kPollWrite,  0},
        {1023,  kPollRead,  0},
        { 777,          0,  0}
    };
    if (InvokeForeground(Syscall::POLL, reinterpret_cast<uintptr_t>(entries), 4, 0) != 3 ||
        entries[0].result_ || entries[1].result_ != kPollWrite || entries[2].result_ != kPollRead ||
        entries[3].result_ != kPollInvalid ||
        InvokeForeground(Syscall::POLL, top - 1, 1, 0) != -kFault) {
        Exit(12);
    }
    // Leave the unlinked file and high ROM alias open for exit cleanup.
    g_zero    = 99;
    g_initial = 17;
    Exit(
        InvokeForeground(Syscall::WRITE, 2, address, sizeof(report) - 1) == sizeof(report) - 1 ? 0
                                                                                               : 8);
#elif defined(MINIOS_PROBE_FAULT)
    const uint8_t byte = *reinterpret_cast<const volatile uint8_t*>(MINIOS_PROBE_KERNEL);
    Exit(byte == 0 ? 1 : 2);
#elif defined(MINIOS_PROBE_CODE)
    const uintptr_t entry = reinterpret_cast<uintptr_t>(_start) & ~uintptr_t{1};
    *reinterpret_cast<volatile uint8_t*>(entry) = 0;
    Exit(3);
#elif defined(MINIOS_PROBE_GUARD)
    using namespace XOS::MiniOS::Detail;
    constexpr uintptr_t guard =
        kForegroundBase + (kForegroundStackFirstPage - 1) * kForegroundPageBytes;
    *reinterpret_cast<volatile uint8_t*>(guard) = 0;
    Exit(4);
#elif defined(MINIOS_PROBE_NOEXEC)
    uintptr_t address = reinterpret_cast<uintptr_t>(&g_instruction);
#if defined(__thumb__)
    address |= 1;
#endif
    // Keep the indirect call and the original data address visible in the machine code.
    asm volatile("" : "+r"(address));
    reinterpret_cast<void (*)()>(address)();
    Exit(5);
#elif defined(MINIOS_PROBE_WAIT)
    static constexpr char waiting[] = "waiting\n";
    static constexpr char reading[] = "reading\n";
    char byte = 0;
    const auto buffer = reinterpret_cast<uintptr_t>(&byte);
    PollEntry input[] = {{0, kPollRead, 99}, {7, kPollRead, 99}};
    const auto entries = reinterpret_cast<uintptr_t>(input);
    if (InvokeForeground(Syscall::DUP2, 0, 7, 0) != 7 ||
        InvokeForeground(Syscall::READ, 0, 0, 0) ||
        InvokeForeground(Syscall::READ, 7, 1, 1) != -kFault ||
        InvokeForeground(Syscall::POLL, entries, 2, 12) || input[0].result_ || input[1].result_ ||
        InvokeForeground(Syscall::POLL, 0, 0, 65)) {
        Exit(13);
    }
    InvokeForeground(Syscall::WRITE, 1, reinterpret_cast<uintptr_t>(waiting), sizeof(waiting) - 1);
    if (InvokeForeground(Syscall::POLL, entries, 2, 1500) != 2 ||
        input[0].result_ != kPollRead || input[1].result_ != kPollRead ||
        InvokeForeground(Syscall::POLL, entries, 2, 0) != 2 ||
        InvokeForeground(Syscall::READ, 7, buffer, 1) != 1 || byte != 'A' ||
        InvokeForeground(Syscall::POLL, entries, 2, 0)) {
        Exit(14);
    }
    InvokeForeground(Syscall::WRITE, 1, reinterpret_cast<uintptr_t>(reading), sizeof(reading) - 1);
    if (InvokeForeground(Syscall::READ, 0, buffer, 1) != 1 || byte != 'B') {
        Exit(15);
    }
    // The watchdog must resume after the UART wait.
    for (;;) {
        asm volatile("" ::: "memory");
    }
#elif defined(MINIOS_PROBE_SPIN)
    for (;;) {
        asm volatile("" ::: "memory");
    }
#endif
}
