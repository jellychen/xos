/**
 * @file file-info.h
 * @brief Describes one ordinary workspace entry at lookup time.
 */

#ifndef XOS_WORKSPACE_FILE_INFO_H
#define XOS_WORKSPACE_FILE_INFO_H

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <optional>

namespace XOS {

/**
 * @brief Describes one ordinary workspace entry at lookup time.
 */
struct WorkspaceFileInfo {
    /**
     * @brief Normalized name relative to the current workspace.
     */
    std::filesystem::path relative_path_;

    /**
     * @brief Checked host path observed during lookup.
     */
    std::filesystem::path absolute_path_;

    /**
     * @brief Final name including its extension.
     */
    std::filesystem::path name_;

    /**
     * @brief Final name without its last extension.
     */
    std::filesystem::path stem_;

    /**
     * @brief Last extension including the dot, or an empty path.
     */
    std::filesystem::path extension_;

    /**
     * @brief Relative parent, empty at the root.
     */
    std::filesystem::path parent_path_;

    /**
     * @brief Native file kind.
     */
    std::filesystem::file_type type_ = std::filesystem::file_type::none;

    /**
     * @brief Logical file length in bytes, zero for directories.
     */
    std::uintmax_t size_ = 0;

    /**
     * @brief Allocated bytes when the host reports them.
     */
    std::optional<std::uintmax_t> allocated_size_;

    /**
     * @brief Last modification time in the filesystem clock.
     */
    std::filesystem::file_time_type modified_time_{};

    /**
     * @brief Birth time when available.
     */
    std::optional<std::chrono::system_clock::time_point> creation_time_;

    /**
     * @brief Last access time when available.
     */
    std::optional<std::chrono::system_clock::time_point> access_time_;

    /**
     * @brief Native permission bits as exposed by the standard library.
     */
    std::filesystem::perms permissions_ = std::filesystem::perms::unknown;

    /**
     * @brief Dot name or native hidden attribute.
     */
    bool hidden_ = false;

    /**
     * @brief No write permission bits, independent of effective process access.
     */
    bool read_only_ = false;

    /**
     * @brief Number of hard links to this entry.
     */
    std::uintmax_t link_count_ = 0;

    /**
     * @brief Host file number local to its volume, if available.
     */
    std::optional<std::uintmax_t> file_id_;

    /**
     * @brief Volume identifier accompanying the file number.
     */
    std::optional<std::uintmax_t> volume_id_;
};

}

#endif
