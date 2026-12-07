/**
 * @file darwin-storage.cc
 * @brief Reads mounted volume metadata from Darwin's cached mount table.
 */

#include "../../storage-internal.h"
#include "../../backend-internal.h"

#include <cerrno>
#include <limits>

#include <sys/mount.h>

namespace XOS::Platform::Internal {

/**
 * @brief Copies the mount table using process-owned storage for concurrent readers.
 * @return Mounted volume metadata or the native enumeration error.
 */
Result<std::vector<StorageVolumeInfo>> ReadNativeStorageVolumes() {
    const auto count = getfsstat(nullptr, 0, MNT_NOWAIT);
    if (count < 0) {
        return FileError(std::error_code(errno, std::system_category()));
    }

    // Retry a full buffer because another volume may have mounted after the count.
    std::size_t capacity = static_cast<std::size_t>(count) + 16;
    for (int attempt = 0; attempt < 4; ++attempt) {
        if (capacity > std::numeric_limits<int>::max() / sizeof(struct statfs)) {
            break;
        }
        std::vector<struct statfs> mounts(capacity);
        const auto                 bytes  = static_cast<int>(mounts.size() * sizeof(struct statfs));
        const auto                 copied = getfsstat(mounts.data(), bytes, MNT_NOWAIT);
        if (copied < 0) {
            return FileError(std::error_code(errno, std::system_category()));
        }
        if (static_cast<std::size_t>(copied) >= mounts.size()) {
            capacity *= 2;
            continue;
        }

        std::vector<StorageVolumeInfo> volumes;
        volumes.reserve(copied);
        for (int index = 0; index < copied; ++index) {
            const auto& mount = mounts[index];
            volumes.push_back(
                {.id_ = std::to_string(mount.f_fsid.val[0]) + ":" +
                        std::to_string(mount.f_fsid.val[1]),
                 .source_       = mount.f_mntfromname,
                 .filesystem_   = mount.f_fstypename,
                 .mount_points_ = {std::filesystem::path(mount.f_mntonname)},
                 .read_only_    = (mount.f_flags & MNT_RDONLY) != 0,
                 .local_        = (mount.f_flags & MNT_LOCAL) != 0});
        }
        return volumes;
    }
    return Unavailable("The Darwin mount table changed during enumeration");
}

}  // namespace XOS::Platform::Internal
