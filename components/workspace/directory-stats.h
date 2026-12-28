/**
 * @file directory-stats.h
 * @brief Summarizes descendants without following links.
 */

#ifndef XOS_WORKSPACE_DIRECTORY_STATS_H
#define XOS_WORKSPACE_DIRECTORY_STATS_H

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>

namespace XOS {

/**
 * @brief Summarizes descendants without following links.
 */
struct WorkspaceDirectoryStats {
    /**
     * @brief Number of regular files.
     */
    std::uintmax_t file_count_ = 0;

    /**
     * @brief Number of directories excluding the starting directory.
     */
    std::uintmax_t directory_count_ = 0;

    /**
     * @brief Number of links and special entries.
     */
    std::uintmax_t other_count_ = 0;

    /**
     * @brief Sum of regular file lengths in bytes.
     */
    std::uintmax_t total_size_ = 0;

    /**
     * @brief Allocated file bytes, absent when any allocation is unavailable.
     */
    std::optional<std::uintmax_t> allocated_size_ = 0;

    /**
     * @brief Hidden files and directories.
     */
    std::uintmax_t hidden_count_ = 0;

    /**
     * @brief Empty directories excluding the starting directory.
     */
    std::uintmax_t empty_directory_count_ = 0;

    /**
     * @brief Greatest relative depth, with immediate children at depth one.
     */
    std::size_t max_depth_ = 0;

    /**
     * @brief First largest file in ascending workspace path order.
     */
    std::optional<std::filesystem::path> largest_file_;

    /**
     * @brief Most recent file or directory modification.
     */
    std::optional<std::filesystem::file_time_type> latest_modified_time_;
};

}

#endif
