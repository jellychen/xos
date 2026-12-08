/**
 * @file descriptor.h
 * @brief Provides low-level native descriptor operations from Python os.
 */

#ifndef NXR_OS_DESCRIPTOR_H
#define NXR_OS_DESCRIPTOR_H

#include "result.h"

#include "common/path/path.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace XOS::OS {

/**
 * @brief Open a non-inheritable descriptor (Python os.open).
 * @param path Path in UTF-8 on Windows or native bytes on POSIX.
 * @param flags Native O_* access and creation flags.
 * @param mode Creation permission bits before the process umask.
 * @return Caller-owned descriptor or an error.
 */
[[nodiscard]] Result<int> Open(XOS::Common::Path::PathView path, int flags, unsigned mode = 0666);

/**
 * @brief Close a descriptor (Python os.close).
 * @param fd Borrowed native file descriptor.
 * @return Success or an error.
 */
[[nodiscard]] Result<void> Close(int fd);

/**
 * @brief Duplicate a descriptor without making it inheritable (Python os.dup).
 * @param fd Borrowed native file descriptor.
 * @return Caller-owned descriptor or an error.
 */
[[nodiscard]] Result<int> Dup(int fd);

/**
 * @brief Read one chunk from a descriptor (Python os.read).
 * @param fd Borrowed native file descriptor.
 * @param size Maximum number of bytes to read.
 * @return Owned bytes, empty at EOF, or an error.
 */
[[nodiscard]] Result<std::vector<std::byte>> Read(int fd, std::size_t size);

/**
 * @brief Write one chunk to a descriptor (Python os.write).
 * @param fd Borrowed native file descriptor.
 * @param bytes Borrowed bytes valid until the call returns.
 * @return Number of bytes written, possibly partial, or an error.
 */
[[nodiscard]] Result<std::size_t> Write(int fd, std::span<const std::byte> bytes);

/**
 * @brief Reposition a descriptor (Python os.lseek).
 * @param fd Borrowed native file descriptor.
 * @param offset Byte offset interpreted according to whence.
 * @param whence Native SEEK_* origin.
 * @return New offset in bytes or an error.
 */
[[nodiscard]] Result<std::int64_t> LSeek(int fd, std::int64_t offset, int whence);

/**
 * @brief Flush data and metadata to storage (Python os.fsync).
 * @param fd Borrowed native file descriptor.
 * @return Success or an error.
 */
[[nodiscard]] Result<void> FSync(int fd);

/**
 * @brief Resize a file referred to by a descriptor (Python os.ftruncate).
 * @param fd Borrowed native file descriptor.
 * @param size Desired length in bytes.
 * @return Success or an error.
 */
[[nodiscard]] Result<void> FTruncate(int fd, std::int64_t size);

/**
 * @brief Test whether a descriptor refers to a terminal (Python os.isatty).
 * @param fd Borrowed native file descriptor.
 * @return True for a terminal, false for other descriptors, or unsupported.
 */
[[nodiscard]] Result<bool> IsATty(int fd);

/**
 * @brief Read a descriptor inheritance flag (Python os.get_inheritable).
 * @param fd Borrowed native file descriptor.
 * @return True if inherited across exec, false otherwise, or an error.
 */
[[nodiscard]] Result<bool> GetInheritable(int fd);

/**
 * @brief Change a descriptor inheritance flag (Python os.set_inheritable).
 * @param fd Borrowed native file descriptor.
 * @param inheritable True to retain the descriptor when a child replaces its process image.
 * @return Success or an error.
 */
[[nodiscard]] Result<void> SetInheritable(int fd, bool inheritable);

}  // namespace XOS::OS

#endif  // NXR_OS_DESCRIPTOR_H
