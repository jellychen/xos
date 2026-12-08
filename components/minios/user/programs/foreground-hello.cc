/**
 * @file foreground-hello.cc
 * @brief Small native executable using the foreground syscall ABI.
 */

#include "user/foreground-call.h"

/**
 * @brief Writes to the console from user mode and exits successfully.
 */
extern "C" [[noreturn]] void _start() noexcept {
    using XOS::MiniOS::Abi::Syscall;
    using XOS::MiniOS::User::InvokeForeground;
    static const char greeting[] = "hello from " MINIOS_ARCH_NAME " user mode\n";
    const auto        count      = InvokeForeground(
        Syscall::WRITE, 1, reinterpret_cast<uintptr_t>(greeting), sizeof(greeting) - 1);
    InvokeForeground(Syscall::EXIT_PROCESS, count == sizeof(greeting) - 1 ? 0 : 1, 0, 0);
    __builtin_unreachable();
}
