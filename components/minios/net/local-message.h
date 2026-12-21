/**
 * @file local-message.h
 * @brief Scoped ancillary data and queued descriptor ownership.
 */

#ifndef MINIOS_NET_LOCAL_MESSAGE_H
#define MINIOS_NET_LOCAL_MESSAGE_H

#include "user/include/sys/message.h"

#include <stdint.h>

namespace XOS::MiniOS::Detail {

struct LocalRight;
struct OpenDescription;
struct Process;

/**
 * @brief Owns staged or queued rights in receive order, keyed by ring sequence.
 */
struct LocalMessage {
    /**
     * @brief Creates an empty, uniquely owned queue of descriptor references.
     */
    LocalMessage() noexcept                      = default;
    LocalMessage(const LocalMessage&)            = delete;
    LocalMessage& operator=(const LocalMessage&) = delete;

    /**
     * @brief In-flight descriptor list with constant-time append.
     */
    LocalRight* first_ = nullptr;

    /**
     * @brief Tail of the queued descriptor transfers.
     */
    LocalRight* last_ = nullptr;

    /**
     * @brief Snapshot of a user message and receive descriptor flags.
     */
    msghdr header_{};

    /**
     * @brief Descriptor creation flags applied to received rights.
     */
    unsigned flags_ = 0;

    /**
     * @brief Releases unreceived or unsuccessfully staged rights.
     */
    ~LocalMessage() noexcept;

    /**
     * @brief Validates and retains all outgoing rights before writing payload.
     * @param process Sending process.
     * @return Zero or negative error.
     */
    [[nodiscard]] int Import(Process& process) noexcept;

    /**
     * @brief Moves rights from a completed send to the receiver.
     * @param source Prepared message.
     * @param start Absolute position of the first byte.
     * @param bytes Occupied bytes including record framing.
     */
    void Append(LocalMessage& source, uint64_t start, size_t bytes) noexcept;

    /**
     * @brief Limits stream reads to the first ancillary boundary.
     * @param head Absolute read position.
     * @param bytes Requested payload.
     * @return Readable prefix.
     */
    [[nodiscard]] size_t Prefix(uint64_t head, size_t bytes) const noexcept;

    /**
     * @brief Checks output space for control data before copying payload.
     * @param process Receiving process.
     * @param end Exclusive end of the read.
     * @param output Optional receive message.
     * @return True if the requested control area can be written.
     */
    [[nodiscard]] bool Prepare(Process& process, uint64_t end, LocalMessage* output) const noexcept;

    /**
     * @brief Installs aliases that fit and releases discarded references.
     * @param process Receiving process.
     * @param end Exclusive end of the read.
     * @param output Optional receive message.
     * @param peek Preserve all rights on a non-consuming read.
     */
    void Deliver(Process& process, uint64_t end, LocalMessage* output, bool peek) noexcept;
};

/**
 * @brief Imports a local socket message and dispatches the payload operation.
 * @param process Calling process.
 * @param file Local socket.
 * @param args Saved syscall arguments.
 * @param reading True for recvmsg.
 * @param progress Optional cumulative byte count for a blocking stream receive.
 * @return Byte count, wait marker or negative error.
 */
[[nodiscard]] int TransferMessage(
    Process&         process,
    OpenDescription& file,
    const uint64_t*  args,
    bool             reading,
    size_t*          progress = nullptr) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
