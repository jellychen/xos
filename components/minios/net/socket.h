/**
 * @file socket.h
 * @brief Per-process UDP descriptors and validated POSIX socket calls.
 */

#ifndef MINIOS_NET_SOCKET_H
#define MINIOS_NET_SOCKET_H

#include "abi/syscall.h"
#include "process/task.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Performs one supported socket syscall for a process.
 * @param process Resource owner and user address space.
 * @param call Socket operation.
 * @param args Borrowed syscall registers.
 * @return Signed ABI result or the descriptor wait marker.
 */
[[nodiscard]] int64_t
DispatchSocket(Process& process, Abi::Syscall call, const uint64_t* args) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
