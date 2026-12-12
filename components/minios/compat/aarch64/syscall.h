/**
 * @file syscall.h
 * @brief Dispatch adapters for explicit Linux AArch64 executables.
 */

#ifndef MINIOS_COMPAT_AARCH64_SYSCALL_H
#define MINIOS_COMPAT_AARCH64_SYSCALL_H

#include "abi/syscall.h"
#include "process/task.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Resolves compatible Linux calls to existing native syscall handlers.
 * @param process Caller, used for descriptor-dependent translation.
 * @param number Linux syscall number from x8.
 * @param args In/out six-element copy of the original syscall arguments.
 * @param native Receives the corresponding MiniOS syscall on success.
 * @return True if the call can use a native handler with these arguments.
 */
[[nodiscard]] bool TranslateCompatSyscall(
    const Process& process,
    uint64_t       number,
    uint64_t (&args)[6],
    Abi::Syscall& native) noexcept;

/**
 * @brief Handles Linux-specific syscall semantics and data layouts.
 * @param process Current Linux ABI process.
 * @param number Linux syscall number.
 * @param args Original register arguments.
 * @return Signed Linux ABI result, with ENOSYS for an unsupported call.
 */
[[nodiscard]] int64_t
DispatchCompatSyscall(Process& process, uint64_t number, const uint64_t* args) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
