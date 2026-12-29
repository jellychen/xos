/**
 * @file file-native.h
 * @brief Internal filesystem operations used by the regular-file owner.
 */

#ifndef COMMON_FILES_FILE_NATIVE_H
#define COMMON_FILES_FILE_NATIVE_H

#include "file.h"

namespace XOS::Common::Detail {

#ifdef _WIN32
/**
 * @brief Publish a file by rename, retaining existing readers of the old file where supported.
 * @param source Absolute name of the regular file to move.
 * @param destination Absolute name to replace on the same volume.
 * @return Empty status or the native rename error.
 * @throws std::bad_alloc If the extended rename request cannot be allocated.
 */
[[nodiscard]] std::error_code ReplaceFileByRename(
    const std::filesystem::path& source,
    const std::filesystem::path& destination);
#endif

/**
 * @brief Open and verify a regular file before committing any requested truncation.
 * @param path Valid native filesystem path.
 * @param options Valid access and creation options.
 * @param shareWrite Whether Windows permits simultaneous writable opens.
 * @return Non-inheritable owned handle or an error.
 */
[[nodiscard]] Result<File::Native, std::error_code> OpenRegularFile(
    const std::filesystem::path& path,
    FileOpenOptions              options,
    bool                         shareWrite) noexcept;

/**
 * @brief Close a native file handle once.
 * @param handle Owned non-inheritable handle being released.
 * @return Empty status or the native error.
 */
[[nodiscard]] std::error_code CloseNativeFile(File::Native handle) noexcept;

/**
 * @brief Duplicate a handle to the same file.
 * @param handle Borrowed open handle.
 * @return Non-inheritable owned duplicate or a native error.
 */
[[nodiscard]] Result<File::Native, std::error_code> DuplicateNativeFile(
    File::Native handle) noexcept;

/**
 * @brief Read at an explicit byte offset or advance the native file position.
 * @param handle Borrowed file handle.
 * @param offset Valid nonnegative byte offset, or -1 to use the native file position.
 * @param output Nonempty writable destination.
 * @return Count actually read or a native error.
 */
[[nodiscard]] Result<std::size_t, std::error_code>
ReadNativeFile(File::Native handle, std::int64_t offset, std::span<std::uint8_t> output) noexcept;

/**
 * @brief Write at a byte offset or append using a native append operation.
 * @param handle Borrowed file handle with the appropriate access granted by its owner.
 * @param offset Nonnegative byte offset, or -1 to append.
 * @param input Nonempty byte range to write.
 * @return Count actually written or a native error.
 */
[[nodiscard]] Result<std::size_t, std::error_code> WriteNativeFileAt(
    File::Native                  handle,
    std::int64_t                  offset,
    std::span<const std::uint8_t> input) noexcept;

/**
 * @brief Query the current length of an open regular file.
 * @param handle Borrowed file handle.
 * @return File length in bytes or the native error.
 */
[[nodiscard]] Result<std::int64_t, std::error_code> GetNativeFileLength(
    File::Native handle) noexcept;

/**
 * @brief Retrieve metadata using the open handle.
 * @param handle Borrowed file handle.
 * @return Snapshot of the native file metadata or an error.
 */
[[nodiscard]] Result<FileInfo, std::error_code> GetNativeFileInfo(File::Native handle) noexcept;

/**
 * @brief Set timestamps using the open handle.
 * @param handle Borrowed file handle with attribute write access.
 * @param lastAccessed Wall-clock access time.
 * @param lastModified Wall-clock content modification time.
 * @return Empty status or an error.
 */
[[nodiscard]] std::error_code
SetNativeFileTimes(File::Native handle, FileTime lastAccessed, FileTime lastModified) noexcept;

/**
 * @brief Resize an open regular file.
 * @param handle Borrowed writable file handle.
 * @param length Nonnegative byte length.
 * @return Empty status or a native error.
 */
[[nodiscard]] std::error_code SetNativeFileLength(
    File::Native handle,
    std::int64_t length) noexcept;

/**
 * @brief Synchronize an open regular file with its underlying storage.
 * @param handle Borrowed file handle with write access.
 * @return Empty status or a native error.
 */
[[nodiscard]] std::error_code FlushNativeFile(File::Native handle) noexcept;

/**
 * @brief Try to acquire or release a native whole-file lock.
 * @param handle Borrowed file handle.
 * @param mode Lock to acquire, or empty to release.
 * @return Empty status, contention, an unsupported status, or a native error.
 */
[[nodiscard]] std::error_code SetNativeFileLock(
    File::Native                  handle,
    std::optional<File::LockMode> mode) noexcept;

}  // namespace XOS::Common::Detail

#endif  // COMMON_FILES_FILE_NATIVE_H
