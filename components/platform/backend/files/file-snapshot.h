/**
 * @file file-snapshot.h
 * @brief Stores the metadata used to compare filesystem observations.
 */

#ifndef NXR_PLATFORM_BACKEND_FILES_FILE_SNAPSHOT_H
#define NXR_PLATFORM_BACKEND_FILES_FILE_SNAPSHOT_H

#include "../result.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <stop_token>
#include <system_error>
#include <utility>
#include <vector>

namespace XOS::Platform::Internal {

/**
 * @brief Captures observable metadata without reading file contents.
 */
struct FileEntry {
    std::filesystem::file_type type_;
    std::filesystem::perms     permissions_;

    // Native volume and file identifiers distinguish replacements at the same path.
    std::optional<std::array<std::uintmax_t, 2>> identity_{};

    // Native modification and change timestamps exclude directory child-list updates.
    std::array<std::intmax_t, 2>                modified_{};
    std::optional<std::array<std::intmax_t, 2>> changed_{};
    std::uintmax_t                              size_ = 0;
    std::filesystem::path                       link_{};

    /**
     * @brief Detects a change using metadata present in both scans.
     * @param other Snapshot entry for comparison.
     * @return True if any comparable metadata changed.
     */
    bool ChangedFrom(const FileEntry& other) const;

    /**
     * @brief Detects a replacement when both observations have usable native identities.
     * @param other Snapshot entry for the same path.
     * @return True when the path refers to a different filesystem object.
     */
    bool WasReplaced(const FileEntry& other) const;
};

/**
 * @brief Stores the watched root first, followed by its children in path order.
 */
using FileSnapshot = std::vector<std::pair<std::filesystem::path, FileEntry>>;

/**
 * @brief Captures native metadata without following a symlink at the final path component.
 * @param path Absolute path to inspect.
 * @param error Receives any failure that prevents the path from being observed.
 * @return Observed metadata, or an empty value when the entry could not be read.
 */
[[nodiscard]] std::optional<FileEntry> ReadFileMetadata(
    const std::filesystem::path& path,
    std::error_code&             error);

/**
 * @brief Reads the watched path and any children in its configured scope.
 * @param root Absolute watch path. A missing root produces an empty snapshot.
 * @param recursive Whether to include nested entries in real directories.
 * @param snapshot Reusable output buffer. Only usable if the scan succeeds.
 * @param maxEntries Maximum entries to retain including the root, or zero for unlimited.
 * @param stop Cancellation checked between filesystem operations.
 * @return Success after a complete scan or a portable error.
 */
[[nodiscard]] ActionResult ReadFileSnapshot(
    const std::filesystem::path& root,
    bool                         recursive,
    FileSnapshot&                snapshot,
    std::size_t                  maxEntries,
    std::stop_token              stop = {});

}  // namespace XOS::Platform::Internal

#endif  // NXR_PLATFORM_BACKEND_FILES_FILE_SNAPSHOT_H
