/**
 * @file shutil.h
 * @brief High-level file, directory and archive functions modeled on Python's shutil.
 */

#ifndef COMMON_FILES_SHUTIL_SHUTIL_H
#define COMMON_FILES_SHUTIL_SHUTIL_H

#include "archive.h"
#include "disk-usage.h"
#include "tree-options.h"
#include "../file.h"

#include <iosfwd>
#include <optional>
#include <variant>

namespace XOS::Common::Shutil {

/**
 * @brief A missing owner or group, numeric identifier, or borrowed account name.
 */
using Account = std::variant<std::monostate, std::uint64_t, std::string_view>;

/**
 * @brief Copies bytes from current file positions with caller-supplied temporary storage.
 * @param source Readable file.
 * @param destination Writable file.
 * @param buffer Nonempty writable scratch space.
 * @return Empty error code on success or the first transfer error.
 */
[[nodiscard]] std::error_code
CopyFileObj(File& source, File& destination, std::span<std::uint8_t> buffer);

/**
 * @brief Copy bytes from current file positions with the default buffer.
 * @param source Readable file.
 * @param destination Writable file.
 * @return Empty code on success or the first transfer error.
 */
[[nodiscard]] std::error_code CopyFileObj(File& source, File& destination);

/**
 * @brief Copies a stream to EOF using bounded storage.
 * @param source Readable stream, read from its current position.
 * @param destination Writable stream, not flushed by this operation.
 * @param bufferSize Chunk size in bytes, with zero selecting the default.
 * @return Empty error code on success or an I/O error, including exceptions thrown
 *         by a stream buffer during transfer.
 * @throws std::bad_alloc If an allocation failure reaches the caller.
 */
[[nodiscard]] std::error_code
CopyFileObj(std::istream& source, std::ostream& destination, std::size_t bufferSize = 0);

/**
 * @brief Copy file contents to an exact destination filename.
 * @param source Source file or link.
 * @param destination Exact target name.
 * @param followSymlinks Whether to copy the target of a symbolic link.
 * @return Destination path or an error.
 */
[[nodiscard]] Path::PathResult<std::filesystem::path>
CopyFileContents(Path::PathView source, Path::PathView destination, bool followSymlinks = true);

/**
 * @brief Copy mode bits while preserving contents and ownership.
 * @param source Source path.
 * @param destination Destination path.
 * @param followSymlinks Follow links unless both arguments are links and this is false.
 * @return Empty error code on success or a native error.
 */
[[nodiscard]] std::error_code
CopyMode(Path::PathView source, Path::PathView destination, bool followSymlinks = true);

/**
 * @brief Copy mode bits and available access and modification times.
 * @param source Source path.
 * @param destination Destination path.
 * @param followSymlinks Follow links unless both arguments are links and this is false.
 * @return Empty error code on success or a native error.
 */
[[nodiscard]] std::error_code
CopyStat(Path::PathView source, Path::PathView destination, bool followSymlinks = true);

/**
 * @brief Copy file data and mode bits, accepting a directory destination.
 * @param source Source file.
 * @param destination Target name or directory.
 * @param followSymlinks Whether to follow the final source link.
 * @return Resulting destination path or an error.
 */
[[nodiscard]] Path::PathResult<std::filesystem::path>
Copy(Path::PathView source, Path::PathView destination, bool followSymlinks = true);

/**
 * @brief Copy file data and supported stat metadata, accepting a directory destination.
 * @param source Source file.
 * @param destination Target name or directory.
 * @param followSymlinks Whether to follow the final source link.
 * @return Resulting destination path or an error.
 */
[[nodiscard]] Path::PathResult<std::filesystem::path>
Copy2(Path::PathView source, Path::PathView destination, bool followSymlinks = true);

/**
 * @brief Copy a directory tree recursively.
 * @param source Existing source directory.
 * @param destination Exact destination directory.
 * @param options Borrowed copy, link and ignore settings.
 * @return Destination directory or the first source or destination error.
 * @details The ignore callback receives the same listing used to select children to copy.
 *          Destinations that resolve inside an active source directory are rejected.
 */
[[nodiscard]] Path::PathResult<std::filesystem::path>
CopyTree(Path::PathView source, Path::PathView destination, const TreeOptions& options = {});

/**
 * @brief Produce a directory filter that accepts shell-style wildcard patterns.
 * @param patterns Borrowed patterns copied into the returned callback.
 * @return Ignore callback for recursive copies.
 * @details Wildcards and bracket ranges operate on Unicode scalars. Malformed
 *          filesystem bytes are matched individually.
 */
[[nodiscard]] IgnoreCallback IgnorePatterns(std::span<const std::string_view> patterns);

/**
 * @brief Produce an ignore callback from a braced list of patterns.
 * @param patterns Patterns copied into the returned callback.
 * @return Ignore callback for recursive copies.
 */
[[nodiscard]] inline IgnoreCallback IgnorePatterns(
    std::initializer_list<std::string_view> patterns) {
    return IgnorePatterns(std::span<const std::string_view>(patterns.begin(), patterns.size()));
}

/**
 * @brief Remove a directory tree without following directory symlinks.
 * @param path Root directory to remove.
 * @param ignoreErrors Suppress filesystem errors when true.
 * @return Empty error code when complete or an error.
 */
[[nodiscard]] std::error_code RmTree(Path::PathView path, bool ignoreErrors = false);

/**
 * @brief Move a file or directory, falling back to copy and removal across filesystems.
 * @param source Existing file, directory or link.
 * @param destination Exact destination or an existing directory.
 * @param copyFunction Optional override for the cross-device copy.
 * @return Actual destination or an error.
 */
[[nodiscard]] Path::PathResult<std::filesystem::path>
Move(Path::PathView source, Path::PathView destination, const CopyCallback& copyFunction = {});

/**
 * @brief Query filesystem capacity, occupied blocks and caller-available capacity.
 * @param path Existing entry on the volume.
 * @return Space information or a system error.
 */
[[nodiscard]] Path::PathResult<DiskUsageInfo> DiskUsage(Path::PathView path);

/**
 * @brief Change a file's owner or group by name or numeric POSIX identifier.
 * @param path Entry to change.
 * @param user User name or identifier, or monostate to preserve it.
 * @param group Group name or identifier, or monostate to preserve it.
 * @param followSymlinks Whether to change a link's target or the link itself.
 * @return Empty code on success or an error including operation_not_supported.
 */
[[nodiscard]] std::error_code Chown(
    Path::PathView path,
    const Account& user           = {},
    const Account& group          = {},
    bool           followSymlinks = true);

/**
 * @brief Find the executable that would be selected by a path search.
 * @param command Executable name or explicit path.
 * @param mode Access mask, with bits 1, 2 and 4 for execute, write and read.
 * @param searchPath Explicit path list, or nullopt to consult the environment.
 * @return Executable path or no value if no candidate qualifies.
 */
[[nodiscard]] std::optional<std::filesystem::path>
Which(Path::PathView command, int mode = 1, std::optional<std::string_view> searchPath = {});

/**
 * @brief Get terminal columns and lines using the environment and stdout terminal.
 * @param fallback Columns and lines to use when a value is unavailable.
 * @return Columns followed by lines.
 */
[[nodiscard]] std::pair<unsigned, unsigned> GetTerminalSize(
    std::pair<unsigned, unsigned> fallback = {80, 24});

}  // namespace XOS::Common::Shutil

#endif  // COMMON_FILES_SHUTIL_SHUTIL_H
