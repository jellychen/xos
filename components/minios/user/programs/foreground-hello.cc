/**
 * @file foreground-hello.cc
 * @brief Small native executable using the foreground syscall ABI.
 */

#include "user/include/unistd.h"

/**
 * @brief Writes to the console from user mode and exits successfully.
 */
extern "C" [[noreturn]] void _start() noexcept {
    static const char greeting[] = "hello from " MINIOS_ARCH_NAME " user mode\n";
    const auto        count      = write(STDOUT_FILENO, greeting, sizeof(greeting) - 1);
    _exit(count == sizeof(greeting) - 1 ? 0 : 1);
}
