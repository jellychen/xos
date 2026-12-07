/**
 * @file tcp-socket.h
 * @brief Binding between process-local descriptors and TCP transport streams.
 */

#ifndef MINIOS_NET_TCP_SOCKET_H
#define MINIOS_NET_TCP_SOCKET_H

#include "abi/syscall.h"
#include "process/task.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Runs a POSIX socket call against a TCP descriptor.
 * @param process Owner of the descriptor and user buffers.
 * @param call Requested syscall.
 * @param args Saved syscall argument registers.
 * @return Signed syscall result or the internal socket wait marker.
 */
[[nodiscard]] int64_t
DispatchTcpSocket(Process& process, Abi::Syscall call, const uint64_t* args) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
