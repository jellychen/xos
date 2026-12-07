/**
 * @file file-status.h
 * @brief Describes metadata compatible with the core fields of Python os.stat_result.
 */

#ifndef NXR_OS_FILE_STATUS_H
#define NXR_OS_FILE_STATUS_H

#include "file-timestamp.h"

#include <cstdint>

namespace XOS::OS {

/**
 * @brief Metadata from a single native file status query.
 */
struct FileStatus {
    /**
     * @brief Native status mode, including file type and permission bits.
     */
    std::uint32_t mode_ = 0;
    /**
     * @brief Filesystem device and inode identifiers.
     */
    std::uint64_t device_ = 0, inode_ = 0;
    /**
     * @brief High word of the file identifier on filesystems with identifiers wider than 64 bits.
     */
    std::uint64_t inode_high_ = 0;
    /**
     * @brief Device number for a device file, or zero when not reported.
     */
    std::uint64_t special_device_ = 0;
    /**
     * @brief Hard link count, owning user ID and owning group ID.
     */
    std::uint64_t links_ = 0, user_ = 0, group_ = 0;
    /**
     * @brief Logical file size in bytes.
     */
    std::int64_t size_ = 0;
    /**
     * @brief Last access, last data modification and last metadata change.
     */
    FileTimestamp accessed_, modified_, changed_;
    /**
     * @brief Win32 file attributes and reparse tag, or zero where they do not apply.
     */
    std::uint32_t file_attributes_ = 0, reparse_tag_ = 0;
};

}  // namespace XOS::OS

#endif  // NXR_OS_FILE_STATUS_H
