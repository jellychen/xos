/**
 * @file attributes.cc
 * @brief Implements POSIX workspace file operations.
 */

#include "../native.h"

#include <sys/stat.h>

namespace XOS::Detail::WorkspaceNative {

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
    info.access_time_ = std::chrono::system_clock::from_time_t(data.st_atime);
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
     * Hosts lacking an exclusive rename require caller coordination across this check.
     */
    std::error_code error;
    if (!replace) {
        const auto type = EntryType(destination);
        if (!type) {
            return type.GetError();
        }
        if (type.GetValue() != std::filesystem::file_type::not_found) {
            return std::make_error_code(std::errc::file_exists);
        }
    }
    std::filesystem::rename(source, destination, error);
    return error;
}

}
