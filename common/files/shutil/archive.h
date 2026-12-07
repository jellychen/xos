/**
 * @file archive.h
 * @brief Declares archive creation, extraction and custom format registration.
 */

#ifndef COMMON_FILES_SHUTIL_ARCHIVE_H
#define COMMON_FILES_SHUTIL_ARCHIVE_H

#include "../../path/path.h"

#include <functional>

namespace XOS::Common::Shutil {

/**
 * @brief Registered or built-in archive format.
 */
struct ArchiveFormat {
    /**
     * @brief Format name, matched without the leading dot.
     */
    std::string name_;

    /**
     * @brief Recognized suffixes, including their dots.
     */
    std::vector<std::string> extensions_;

    /**
     * @brief Human-readable description.
     */
    std::string description_;
};

/**
 * @brief Invoked with an output base name, root directory, and path relative to that root.
 * @details Paths are valid only during the call. Return the produced archive path.
 */
using ArchiveWriter = std::function<Path::PathResult<std::filesystem::path>(
    const std::filesystem::path&,
    const std::filesystem::path&,
    const std::filesystem::path&)>;

/**
 * @brief Invoked with the archive path and extraction directory.
 * @details The callback enforces its own extraction and traversal protection.
 */
using ArchiveReader =
    std::function<std::error_code(const std::filesystem::path&, const std::filesystem::path&)>;

/**
 * @brief Create an archive from a root directory and a relative path.
 * @param baseName Output file path without the archive extension.
 * @param format Built-in or registered format name.
 * @param rootDir Directory from which archive names are interpreted.
 * @param baseDir File or directory to archive relative to rootDir.
 * @return Created path, or an error including operation_not_supported for unavailable formats.
 * @details The built-in writer excludes the output entry when it lies inside the input tree.
 */
[[nodiscard]] Path::PathResult<std::filesystem::path> MakeArchive(
    Path::PathView   baseName,
    std::string_view format,
    Path::PathView   rootDir = ".",
    Path::PathView   baseDir = ".");

/**
 * @brief Extract an archive using its explicit format or the longest registered suffix.
 * @param filename Archive to read.
 * @param extractDir Existing or creatable trusted output directory.
 * @param format Explicit format name, or empty to infer it from filename.
 * @return Empty error code on success, or an extraction or platform error.
 */
[[nodiscard]] std::error_code UnpackArchive(
    Path::PathView   filename,
    Path::PathView   extractDir = ".",
    std::string_view format     = {});

/**
 * @brief List available output archive formats in name order.
 * @return Owned descriptions and suffix lists.
 */
[[nodiscard]] std::vector<ArchiveFormat> GetArchiveFormats();

/**
 * @brief List available input archive formats in name order.
 * @return Owned descriptions and suffix lists.
 */
[[nodiscard]] std::vector<ArchiveFormat> GetUnpackFormats();

/**
 * @brief Register or replace a writer with a caller-provided name.
 * @param format Format metadata copied into the registry.
 * @param writer Owned writer callback.
 * @return Empty code on success, or invalid_argument for an empty name or callback.
 */
[[nodiscard]] std::error_code RegisterArchiveFormat(
    const ArchiveFormat& format,
    ArchiveWriter        writer);

/**
 * @brief Remove an output archive format.
 * @param name Registered format name.
 * @return True if a format was removed.
 */
bool UnregisterArchiveFormat(std::string_view name);

/**
 * @brief Register a reader with unique filename suffixes.
 * @param format Format metadata copied into the registry.
 * @param reader Owned reader callback.
 * @return Empty code on success or an error for invalid or conflicting registration.
 */
[[nodiscard]] std::error_code RegisterUnpackFormat(
    const ArchiveFormat& format,
    ArchiveReader        reader);

/**
 * @brief Remove an input archive format.
 * @param name Registered format name.
 * @return True if a format was removed.
 */
bool UnregisterUnpackFormat(std::string_view name);

}  // namespace XOS::Common::Shutil

#endif  // COMMON_FILES_SHUTIL_ARCHIVE_H
