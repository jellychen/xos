/**
 * @file archive-backend.h
 * @brief Defines the built-in system archiver adapter.
 */

#ifndef COMMON_FILES_SHUTIL_ARCHIVE_BACKEND_H
#define COMMON_FILES_SHUTIL_ARCHIVE_BACKEND_H

#include "detail.h"

namespace XOS::Common::Shutil::Detail {

/**
 * @brief Mapping from a public archive format to its standard extension and writer flags.
 */
struct BuiltinArchive {
    /**
     * @brief Public name accepted when selecting an archive format.
     */
    std::string_view name_;

    /**
     * @brief Canonical filename suffix, including the leading dot.
     */
    std::string_view extension_;

    /**
     * @brief Command-line option used when creating this archive format.
     */
    std::string_view flag_;

    /**
     * @brief Additional suffix accepted when selecting a reader, or empty.
     */
    std::string_view alias_;
};

/**
 * @brief Find the verified system archiver for this platform.
 * @return Native executable path, or an empty path on unsupported hosts.
 */
[[nodiscard]] NativePath ArchiveTool();

/**
 * @brief List recognized built-in formats.
 * @return Immutable built-in descriptions.
 */
[[nodiscard]] std::span<const BuiltinArchive> BuiltinArchives() noexcept;

/**
 * @brief Build an archive and publish it after the archiver finishes.
 * @param format Built-in format descriptor.
 * @param name Output basename.
 * @param root Archive source root.
 * @param base Relative source within root.
 * @return Published archive or an error.
 */
[[nodiscard]] FileResult WriteBuiltinArchive(
    const BuiltinArchive& format,
    const NativePath&     name,
    const NativePath&     root,
    const NativePath&     base);

/**
 * @brief Extract regular data into a trusted directory through private staging.
 * @param filename Archive path.
 * @param target Trusted destination.
 * @return Empty code or a filesystem or backend error.
 */
[[nodiscard]] std::error_code ReadBuiltinArchive(
    const NativePath& filename,
    const NativePath& target);

}  // namespace XOS::Common::Shutil::Detail

#endif  // COMMON_FILES_SHUTIL_ARCHIVE_BACKEND_H
