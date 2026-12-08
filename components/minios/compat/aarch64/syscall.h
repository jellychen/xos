/**
 * @file syscall.h
 * @brief Dispatch adapters for explicit Linux AArch64 executables.
 */

#ifndef MINIOS_COMPAT_AARCH64_SYSCALL_H
#define MINIOS_COMPAT_AARCH64_SYSCALL_H

#include "abi/syscall.h"
#include "process/task.h"

namespace XOS::MiniOS::Detail {

struct Thread;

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

/**
 * @brief Tests whether this is a Linux vectored read or write operation.
 * @param number Linux syscall number.
 * @return True for readv or writev.
 */
[[nodiscard]] bool IsCompatVectorIo(uint64_t number) noexcept;

/**
 * @brief Adapts Linux iovec input to the shared per-descriptor I/O dispatcher.
 * @param thread Calling thread and owner of all vectors.
 * @param number Linux readv or writev.
 * @param args Descriptor, userspace vector pointer and vector count.
 * @param transfer Existing scalar descriptor dispatcher.
 * @return Byte count, negative error, or the internal I/O wait marker.
 */
[[nodiscard]] int64_t CompatVectorIo(
    Thread&         thread,
    uint64_t        number,
    const uint64_t* args,
    int64_t (*transfer)(Thread&, Abi::Syscall, const uint64_t*) noexcept) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
