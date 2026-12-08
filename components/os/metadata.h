/**
 * @file metadata.h
 * @brief Provides file status and permission operations.
 */

#ifndef NXR_OS_METADATA_H
#define NXR_OS_METADATA_H

#include "file-status.h"
#include "result.h"

#include "common/path/path.h"

namespace XOS::OS {

/**
 * @brief Read file status (Python os.stat).
 * @param path Path encoded as UTF-8 on Windows or native bytes on POSIX.
 * @param followSymlinks Whether to resolve the final symbolic link.
 * @return File metadata or an error.
 */
[[nodiscard]] Result<FileStatus> Stat(XOS::Common::Path::PathView path, bool followSymlinks = true);

/**
 * @brief Read file status without following the final link (Python os.lstat).
 * @param path Borrowed path.
 * @return File metadata or an error.
 */
[[nodiscard]] inline Result<FileStatus> LStat(XOS::Common::Path::PathView path) {
    return Stat(path, false);
}

/**
 * @brief Read file status through a descriptor (Python os.fstat).
 * @param fd Borrowed descriptor.
 * @return File metadata or an error.
 */
[[nodiscard]] Result<FileStatus> FStat(int fd);

/**
 * @brief Check path accessibility (Python os.access).
 * @param path Borrowed path.
 * @param mode Native F_OK, R_OK, W_OK or X_OK mask.
 * @return True if access was granted, false if denied, or an error.
 */
[[nodiscard]] Result<bool> Access(XOS::Common::Path::PathView path, int mode);

/**
 * @brief Set a file's permission bits (Python os.chmod).
 * @param path Borrowed path to a file or directory.
 * @param mode Permission bits, including any desired special mode bits.
 * @return Success or an error.
 */
[[nodiscard]] Result<void> Chmod(XOS::Common::Path::PathView path, unsigned mode);

/**
 * @brief Set a descriptor's permission bits (Python os.fchmod).
 * @param fd Borrowed descriptor.
 * @param mode Permission bits, including any desired special mode bits.
 * @return Success or an error.
 */
[[nodiscard]] Result<void> FChmod(int fd, unsigned mode);

/**
 * @brief Change file ownership (Python os.chown or os.lchown).
 * @param path Borrowed path.
 * @param user User ID or minus one to retain the owner.
 * @param group Group ID or minus one to retain the group.
 * @param followSymlinks Whether to resolve the final symbolic link.
 * @return Success or an error.
 */
[[nodiscard]] Result<void> Chown(
    XOS::Common::Path::PathView path,
    std::int64_t           user,
    std::int64_t           group,
    bool                   followSymlinks = true);

/**
 * @brief Change a symbolic link's ownership (Python os.lchown).
 * @param path Borrowed path.
 * @param user User ID or minus one to retain the owner.
 * @param group Group ID or minus one to retain the group.
 * @return Success or an error.
 */
[[nodiscard]] inline Result<void>
LChown(XOS::Common::Path::PathView path, std::int64_t user, std::int64_t group) {
    return Chown(path, user, group, false);
}

/**
 * @brief Change the process's file creation mask (Python os.umask).
 * @param mask New permission mask.
 * @return Previous mask or unsupported.
 */
[[nodiscard]] Result<unsigned> Umask(unsigned mask) noexcept;

/**
 * @brief Resize a file by path (Python os.truncate).
 * @param path Borrowed path.
 * @param size Desired file size in bytes.
 * @return Success or an error.
 */
[[nodiscard]] Result<void> Truncate(XOS::Common::Path::PathView path, std::uintmax_t size);

}  // namespace XOS::OS

#endif  // NXR_OS_METADATA_H
