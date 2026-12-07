/**
 * @file file-info.h
 * @brief Metadata shared by archive entries and mounted local paths.
 */

#ifndef NXR_ROF_FILE_INFO_H
#define NXR_ROF_FILE_INFO_H

#include <chrono>
#include <cstdint>
#include <optional>
#include <string>

namespace XOS::Rof {

/**
 * @brief Snapshot of a file or directory at lookup time.
 */
struct FileInfo {
    /**
     * @brief UTF-8 basename of the requested path, or empty for an unnamed archive root.
     */
    std::string name_;

    /**
     * @brief Logical file length in bytes, or zero for directories.
     */
    std::uint64_t size_ = 0;

    /**
     * @brief Last modification time, when available, as Unix time to millisecond precision.
     */
    std::optional<std::chrono::sys_time<std::chrono::milliseconds>> modified_;

    /**
     * @brief True when the path names a directory.
     */
    bool is_directory_ = false;

    /**
     * @brief True when the archive stores at least one compressed block for this file.
     */
    bool is_compressed_ = false;
};

}  // namespace XOS::Rof

#endif  // NXR_ROF_FILE_INFO_H
