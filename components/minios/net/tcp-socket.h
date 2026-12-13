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
 * @param progress Optional cumulative byte count for a blocking stream receive.
 * @return Signed syscall result or the internal socket wait marker.
 */
[[nodiscard]] int64_t DispatchTcpSocket(
    Process&        process,
    Abi::Syscall    call,
    const uint64_t* args,
    size_t*         progress = nullptr) noexcept;

/**
 * @brief Bytes ready for a transfer, or one pending accept.
 */
size_t TcpAvailable(OpenDescription& file, bool read) noexcept;

/**
 * @brief Checks stream readiness for a borrowed TCP description.
 * @param description Borrowed TCP resource.
 * @param requested Requested readiness bits.
 * @return Available I/O and terminal events.
 */
[[nodiscard]] uint16_t TcpSocketEvents(OpenDescription& description, uint16_t requested) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
