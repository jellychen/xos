/**
 * @file shell.h
 * @brief Entry point for the foreground kernel serial shell.
 */

#ifndef MINIOS_KERNEL_SHELL_H
#define MINIOS_KERNEL_SHELL_H

namespace XOS::MiniOS::Detail {

/**
 * @brief Reads bounded command lines and dispatches commands on the boot CPU.
 */
[[noreturn]] void RunShell() noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
