/**
 * @file foreground.cc
 * @brief Checks hardware user isolation and fault recovery through native ELF entry points.
 */

#include "arch/foreground.h"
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
#elif defined(MINIOS_PROBE_SPIN)
    for (;;) {
        asm volatile("" ::: "memory");
    }
#endif
}
