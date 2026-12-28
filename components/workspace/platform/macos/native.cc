/**
 * @file native.cc
 * @brief Implements macOS workspace file operations.
 */

#include "../native.h"

#include <cerrno>
#include <cstdio>
#include <sys/stat.h>

namespace XOS::Detail::WorkspaceNative {

namespace {
/**
 * @brief Capture errno before another call changes it.
 * @return Native failure in the generic error category.
 */
[[nodiscard]] std::error_code LastError() noexcept {
    return {errno, std::generic_category()};
}
}

/**
 * @brief Populate optional host attributes.
 * @param path Checked absolute host path.
 * @param info Metadata to augment where supported.
 */
void ReadAttributes(const std::filesystem::path& path, WorkspaceFileInfo& info) noexcept {
    /*
     * Optional fields are left unavailable when the host cannot provide a snapshot.
     */
    struct stat data{};
    if (::lstat(path.c_str(), &data) != 0) {
        return;
    }
    info.volume_id_ = data.st_dev;
    info.file_id_   = data.st_ino;
    if (data.st_blocks >= 0) {
        info.allocated_size_ = static_cast<std::uintmax_t>(data.st_blocks) * 512;
    }
    info.hidden_        = info.hidden_ || (data.st_flags & UF_HIDDEN) != 0;
    info.access_time_   = std::chrono::system_clock::from_time_t(data.st_atimespec.tv_sec);
    info.creation_time_ = std::chrono::system_clock::from_time_t(data.st_birthtimespec.tv_sec);
}

/**
 * @brief Rename within a filesystem.
 * @param source Checked original name.
 * @param destination Checked new name.
 * @param replace Permit an occupied destination when true.
 * @return Empty status or a rename error.
 * @throws std::bad_alloc If path allocation fails.
 */
std::error_code Rename(
    const std::filesystem::path& source,
    const std::filesystem::path& destination,
    bool                         replace) {
    /*
     * Use an exclusive rename to prevent a newly occupied destination from being lost.
     */
    const int status = replace ? ::rename(source.c_str(), destination.c_str())
                               : ::renamex_np(source.c_str(), destination.c_str(), RENAME_EXCL);
    return status == 0 ? std::error_code{} : LastError();
}

}
