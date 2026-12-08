/**
 * @file socket.h
 * @brief Per-process UDP descriptors and validated POSIX socket calls.
 */

#ifndef MINIOS_NET_SOCKET_H
#define MINIOS_NET_SOCKET_H

#include "abi/file.h"
#include "abi/syscall.h"
#include "process/task.h"

namespace XOS::MiniOS::Detail {

// Creation flags encoded in the user socket type alongside its protocol.
constexpr uint64_t kSocketCreationFlags = Abi::kOpenNonblock | Abi::kOpenCloseOnExec;

/**
 * @brief Performs one supported socket syscall for a process.
 * @param process Resource owner and user address space.
 * @param call Socket operation.
 * @param args Borrowed syscall registers.
 * @return Signed ABI result or the descriptor wait marker.
 */
[[nodiscard]] int64_t
DispatchSocket(Process& process, Abi::Syscall call, const uint64_t* args) noexcept;

/**
 * @brief Checks current readiness for a socket descriptor.
 * @param description Borrowed UDP or TCP resource.
 * @param requested Requested event bits.
 * @return Supported readiness and error bits.
 */
[[nodiscard]] uint16_t SocketEvents(OpenDescription& description, uint16_t requested) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
