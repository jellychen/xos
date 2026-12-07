/**
 * @file util.h
 * @brief Validates native file paths and reads bounded binary files.
 */

#ifndef COMMON_FILES_UTIL_H
#define COMMON_FILES_UTIL_H

#include "../types/result.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <system_error>
#include <vector>

namespace XOS::Common {

/**
 * @brief Check whether a path can be passed to a native API accepting a terminated string.
 * @param path Relative or absolute filesystem path.
 * @return True if the path is nonempty and has no embedded NUL units.
 */
[[nodiscard]] bool IsValidFilePath(const std::filesystem::path& path) noexcept;

/**
 * @brief Read a regular file through EOF with an explicit byte limit.
 * @param path Path to open. Symbolic links to regular files are followed.
 * @param maxBytes Maximum bytes to retain. Zero accepts only an empty file.
 * @return Owned binary contents, or an error code for the failed operation. A file exceeding
 *         the limit yields std::errc::file_too_large, including growth during the read.
 * @throws std::bad_alloc If storage for the contents cannot be allocated.
 * @details Concurrent file modification can affect the observed contents. The caller must
 *          coordinate with writers when a consistent snapshot is required.
 */
[[nodiscard]] Result<std::vector<std::uint8_t>, std::error_code> ReadFile(
    const std::filesystem::path& path,
    std::size_t                  maxBytes);

/**
 * @brief Flush a private staging file, then atomically replace the destination entry.
 * @param path Destination in an existing trusted directory.
 * @param bytes Borrowed replacement contents.
 * @return Success or an error. Failures before the rename preserve the destination.
 * @throws std::bad_alloc If staging paths cannot be allocated.
 * @details The replacement receives fresh file metadata. Directory crash durability depends
 *          on the filesystem and its synchronization policy.
 */
[[nodiscard]] Result<void, std::error_code> WriteFileAtomically(
    const std::filesystem::path&  path,
    std::span<const std::uint8_t> bytes);

}  // namespace XOS::Common

#endif  // COMMON_FILES_UTIL_H
