/**
 * @file socket.h
 * @brief Per-process UDP descriptors and validated POSIX socket calls.
 */

#ifndef MINIOS_NET_SOCKET_H
#define MINIOS_NET_SOCKET_H

#include "abi/file.h"
#include "abi/syscall.h"
#include "process/task.h"
#include "process/io-vector.h"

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
 * @brief Scatters at most one UDP packet.
 * @param process Receiving process.
 * @param description Valid UDP descriptor.
 * @param vectors Destination buffers.
 * @param entries Number of buffers.
 * @param length Total destination capacity.
 * @return Byte count, error or wait marker.
 */
[[nodiscard]] int ReadDatagram(
    Process&         process,
    OpenDescription& description,
    const IoVectors& vectors,
    unsigned         entries,
    size_t           length) noexcept;

/**
 * @brief Checks current readiness for a socket descriptor.
 * @param description Borrowed UDP or TCP resource.
 * @param requested Requested event bits.
 * @return Supported readiness and error bits.
 */
[[nodiscard]] uint16_t SocketEvents(OpenDescription& description, uint16_t requested) noexcept;

/** @brief Reads or exchanges a named UDP receive budget on the scheduler CPU. */
[[nodiscard]] int
ConfigureReceiveBuffers(AddressSpace& space, const char* name, const uint64_t* args) noexcept;

/** @brief Length of the next queued UDP datagram. */
size_t DatagramLength(const OpenDescription& file) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
