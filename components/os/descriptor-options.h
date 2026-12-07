/**
 * @file descriptor-options.h
 * @brief Provides native pipes, descriptor flags and positional I/O.
 */

#ifndef NXR_OS_DESCRIPTOR_OPTIONS_H
#define NXR_OS_DESCRIPTOR_OPTIONS_H

#include "result.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace XOS::OS {

/**
 * @brief A pipe's caller-owned descriptors, ordered read end and write end.
 */
using PipeEnds = std::array<int, 2>;

/**
 * @brief Create a pipe with non-inheritable descriptors (Python os.pipe).
 * @return Read and write descriptors or an error.
 */
[[nodiscard]] Result<PipeEnds> Pipe();

/**
 * @brief Create a pipe with native flags (Python os.pipe2).
 * @param flags Native pipe flags such as O_CLOEXEC or O_NONBLOCK.
 * @return Read and write descriptors or an error.
 */
[[nodiscard]] Result<PipeEnds> Pipe2(int flags);

/**
 * @brief Duplicate onto a specified descriptor number (Python os.dup2).
 * @param fd Open source descriptor.
 * @param destination Destination descriptor number, potentially already open.
 * @param inheritable Whether the destination is inherited by child processes.
 * @return Destination descriptor or an error.
 */
[[nodiscard]] Result<int> Dup2(int fd, int destination, bool inheritable = true);

/**
 * @brief Close all descriptors in a half-open range (Python os.closerange).
 * @param first First descriptor to close.
 * @param end Exclusive end of the range.
 * @return Success, with individual close errors ignored, or unsupported.
 */
[[nodiscard]] Result<void> CloseRange(int first, int end);

/**
 * @brief Read directly into caller-owned storage (Python os.readinto).
 * @param fd Borrowed descriptor.
 * @param output Writable range valid through the call.
 * @return Bytes read, zero at EOF, or an error.
 */
[[nodiscard]] Result<std::size_t> ReadInto(int fd, std::span<std::byte> output);

/**
 * @brief Read without moving the descriptor's offset (Python os.pread).
 * @param fd Borrowed POSIX file descriptor.
 * @param size Maximum number of bytes to read.
 * @param offset Starting absolute byte offset.
 * @return Owned bytes, empty at EOF, or an error.
 */
[[nodiscard]] Result<std::vector<std::byte>> PRead(int fd, std::size_t size, std::int64_t offset);

/**
 * @brief Write without moving the descriptor's offset (Python os.pwrite).
 * @param fd Borrowed POSIX file descriptor.
 * @param bytes Borrowed bytes to write.
 * @param offset Starting absolute byte offset.
 * @return Number of bytes written or an error.
 */
[[nodiscard]] Result<std::size_t>
PWrite(int fd, std::span<const std::byte> bytes, std::int64_t offset);

/**
 * @brief Test whether the descriptor performs blocking I/O (Python os.get_blocking).
 * @param fd Borrowed POSIX file descriptor.
 * @return True for blocking mode or an error.
 */
[[nodiscard]] Result<bool> GetBlocking(int fd);

/**
 * @brief Change a descriptor's blocking mode (Python os.set_blocking).
 * @param fd Borrowed POSIX file descriptor.
 * @param blocking True to enable blocking I/O.
 * @return Success or an error.
 */
[[nodiscard]] Result<void> SetBlocking(int fd, bool blocking);

/**
 * @brief Change the working directory through a descriptor (Python os.fchdir).
 * @param fd Borrowed descriptor for a directory.
 * @return Success or an error.
 */
[[nodiscard]] Result<void> FChdir(int fd);

}  // namespace XOS::OS

#endif  // NXR_OS_DESCRIPTOR_OPTIONS_H
