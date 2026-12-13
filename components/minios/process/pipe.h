/**
 * @file pipe.h
 * @brief Bounded anonymous byte pipes for user processes.
 */

#ifndef MINIOS_PROCESS_PIPE_H
#define MINIOS_PROCESS_PIPE_H

#include "process/io-vector.h"

namespace XOS::MiniOS::Detail {

struct Process;
struct OpenDescription;
struct WaitQueue;

/**
 * @brief Returns unread bytes or free space at this endpoint.
 */
size_t PipeAvailable(const OpenDescription& file) noexcept;

/**
 * @brief Queries or resizes the shared buffer behind either pipe endpoint.
 */
int ControlPipeSize(OpenDescription& file, bool resize, uint64_t bytes) noexcept;

/*
 * Internal readiness marker used by the scheduler to park descriptor calls.
 */
constexpr int kWaitForIo = -4095;

/**
 * @brief Allocates an anonymous pipe and installs both descriptors in one process.
 * @param process Calling process.
 * @param output User pointer to two writable int descriptors.
 * @param flags O_CLOEXEC and O_NONBLOCK if requested.
 * @return Zero or a negative ABI error.
 */
[[nodiscard]] int OpenPipe(Process& process, uintptr_t output, unsigned flags) noexcept;

/**
 * @brief Moves or duplicates queued bytes between distinct pipes without a user copy.
 */
[[nodiscard]] int SplicePipes(Process& process, const uint64_t* args, bool duplicate) noexcept;

/**
 * @brief Transfers one scalar or vectored request with one queue publication.
 * @param process Caller and buffer owner.
 * @param endpoint Validated endpoint with the requested direction.
 * @param vectors Kernel snapshot of the user ranges.
 * @param entries Number of ranges.
 * @param length Checked sum of all range sizes.
 * @return Bytes transferred, negative error, EOF or kWaitForIo.
 */
[[nodiscard]] int TransferPipe(
    Process&         process,
    OpenDescription& endpoint,
    const IoVectors& vectors,
    unsigned         entries,
    size_t           length) noexcept;

/**
 * @brief Returns readiness for a borrowed read or write pipe description.
 * @param description Pipe endpoint to inspect.
 * @return Standard read, write, hangup and error event bits as applicable.
 */
[[nodiscard]] uint16_t PipeEvents(const OpenDescription& description) noexcept;

/**
 * @brief Identifies the queue for a direct pipe read or write.
 * @param description Open description that might be a pipe endpoint.
 * @return Borrowed endpoint queue or null for another resource.
 */
[[nodiscard]] WaitQueue* PipeWaitQueue(OpenDescription& description) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
