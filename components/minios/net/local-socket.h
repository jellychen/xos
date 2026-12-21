/**
 * @file local-socket.h
 * @brief AF_UNIX transport for socket pairs, listeners and accepted connections.
 */

#ifndef MINIOS_NET_LOCAL_SOCKET_H
#define MINIOS_NET_LOCAL_SOCKET_H

#include "abi/syscall.h"

#include <stddef.h>
#include <stdint.h>

namespace XOS::MiniOS::Detail {

class IoVectors;
class PipeBuffer;
struct LocalMessage;
struct OpenDescription;
struct Process;
struct WaitQueue;

/**
 * @brief Creates an unconnected local stream or sequenced packet endpoint.
 * @param process Caller owning the new descriptor.
 * @param args Domain, type, protocol.
 * @return New descriptor or negative error.
 */
[[nodiscard]] int OpenLocalSocket(Process& process, const uint64_t* args) noexcept;

/**
 * @brief Installs a connected socket pair as one transaction.
 * @param process Owner of the descriptor table.
 * @param args Domain, socket type, protocol and pointer to two integers.
 * @return Zero or a negative errno with no installed descriptors.
 */
[[nodiscard]] int OpenLocalPair(Process& process, const uint64_t* args) noexcept;

/**
 * @brief Handles socket calls and scalar reads or writes on a local endpoint.
 * @param process Calling process.
 * @param file Borrowed local socket.
 * @param call Native or translated socket operation.
 * @param args Saved syscall arguments.
 * @param progress Optional cumulative byte count for a blocking stream receive.
 * @return Transfer count, status, negative errno or wait marker.
 */
[[nodiscard]] int DispatchLocalSocket(
    Process&         process,
    OpenDescription& file,
    Abi::Syscall     call,
    const uint64_t*  args,
    size_t*          progress = nullptr) noexcept;

/**
 * @brief Transfers one stream prefix or one complete record.
 * @param process Owner of the user memory.
 * @param file Local socket description.
 * @param vectors User buffer snapshot.
 * @param entries Number of buffers.
 * @param length Total payload capacity in bytes.
 * @param reading True for receiving.
 * @param flags Per-call socket flags.
 * @param message Optional borrowed ancillary data for message operations.
 * @param progress Cumulative bytes across a blocking stream receive.
 * @return Transferred bytes, negative errno or wait marker.
 */
[[nodiscard]] int TransferLocal(
    Process&         process,
    OpenDescription& file,
    const IoVectors& vectors,
    unsigned         entries,
    size_t           length,
    bool             reading,
    uint64_t         flags    = 0,
    LocalMessage*    message  = nullptr,
    size_t*          progress = nullptr) noexcept;

/**
 * @brief Exchanges a pipe prefix with a local stream, moving aligned pages.
 * @param process Caller for releasing ancillary data on consumption.
 * @param file Connected local stream.
 * @param buffer Pipe ring with stable ownership.
 * @param offset First readable or writable pipe byte.
 * @param limit Maximum transferable bytes after applying pipe bounds.
 * @param toSocket True to send, false to receive.
 * @param nonblock Return EAGAIN instead of waiting.
 * @return Byte count, EOF, negative error or wait marker.
 */
[[nodiscard]] int SpliceLocal(
    Process&         process,
    OpenDescription& file,
    PipeBuffer&      buffer,
    size_t           offset,
    size_t           limit,
    bool             toSocket,
    bool             nonblock) noexcept;

/**
 * @brief Samples level readiness including half-close and final peer close.
 * @param file Local socket description.
 * @return Poll-compatible readiness bits.
 */
[[nodiscard]] uint16_t LocalSocketEvents(OpenDescription& file) noexcept;

/**
 * @brief Reports the next payload length or writable capacity.
 * @param file Local socket description.
 * @param reading True for the input side.
 * @return Payload bytes, excluding record headers.
 */
[[nodiscard]] size_t LocalAvailable(OpenDescription& file, bool reading) noexcept;

#if MINIOS_MODULE_local_sockets
/**
 * @brief Looks up the direct wait queue for a local socket.
 * @param file Borrowed open description.
 * @return Socket wait queue or null for unrelated descriptors.
 */
[[nodiscard]] WaitQueue* LocalWaitQueue(OpenDescription& file) noexcept;

#else
/**
 * @brief No descriptor has a local wait list when the transport is absent.
 * @return Null so the caller can test other descriptor kinds.
 */
[[nodiscard]] inline WaitQueue* LocalWaitQueue(OpenDescription&) noexcept {
    return nullptr;
}
#endif

}  // namespace XOS::MiniOS::Detail

#endif
