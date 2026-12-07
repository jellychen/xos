/**
 * @file file-info.h
 * @brief Describes metadata read from an open regular file.
 */

#ifndef COMMON_FILES_FILE_INFO_H
#define COMMON_FILES_FILE_INFO_H

#include <chrono>
#include <cstdint>
#include <optional>

namespace XOS::Common {

/**
 * @brief Wall-clock file timestamp in Unix microseconds.
 */
using FileTime = std::chrono::sys_time<std::chrono::microseconds>;

/**
 * @brief Size and timestamps provided by the operating system for an open regular file.
 */
struct FileInfo {
    /**
     * @brief Logical file size in bytes.
     */
    std::int64_t size_ = 0;

    /**
     * @brief Last access time when reported by the filesystem.
     */
    std::optional<FileTime> last_accessed_;

    /**
     * @brief Last content modification time when reported by the filesystem.
     */
    std::optional<FileTime> last_modified_;

    /**
     * @brief Actual creation time when reported by the filesystem.
     */
    std::optional<FileTime> creation_time_;
};

}  // namespace XOS::Common

#endif  // COMMON_FILES_FILE_INFO_H
