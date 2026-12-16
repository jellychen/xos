/**
 * @file host.cc
 * @brief Reports macOS mount targets for the configured host driver.
 */

#include "../platform.h"

#ifdef STRATA_MACOS_MOUNT
#include "nfs.h"
#include "fskit.h"
#include "../session.h"

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <sys/mount.h>
#endif

namespace XOS::Strata::Platform {

/**
 * @brief Report compiled mount support independently of runtime driver availability.
 * @return Driver features compiled into this build.
 */
Features Capabilities() noexcept {
#ifdef STRATA_MACOS_MOUNT
    return {true, false};
#else
    return {};
#endif
}

#ifdef STRATA_MACOS_MOUNT

/**
 * @brief Prefer the enabled native FSKit module and otherwise use an isolated local NFSv3 mount.
 * @param session Registration kept alive until the foreground driver exits.
 * @param volume Open volume borrowed for the full mount lifetime.
 * @param target Absolute empty directory on the host.
 * @return Zero after a successful unmount, otherwise minus one with errno set.
 */
int RunDriver(Session& session, MountTree& volume, const std::string& target) {
    if (target.empty() || target.front() != '/' || target.find('\0') != target.npos) {
        errno = EINVAL;
        return -1;
    }
    std::error_code error;
    auto            directory = std::filesystem::canonical(target, error);
    if (error || !std::filesystem::is_directory(directory, error) ||
        !std::filesystem::is_empty(directory, error)) {
        errno = error ? error.value() : EINVAL;
        return -1;
    }
    if (FsKitEnabled()) {
        /*
         * A driver may disappear between discovery and startup. Never remount
         * after ejection, bypass access failures or hide a running driver's I/O error.
         */
        const int result = MountFsKit(session, volume, directory.string());
        if (result == 0 || session.policy_ == MountPolicy::FSKIT_ONLY || !CanFallbackToNfs(errno)) {
            return result;
        }

        /*
         * Revalidate the original target after the asynchronous extension lookup.
         */
        if (std::filesystem::canonical(target, error) != directory || error ||
            !std::filesystem::is_empty(directory, error)) {
            errno = error ? error.value() : EBUSY;
            return -1;
        }
    }
    if (session.State() == MountState::STOPPING) {
        return 0;
    }
    if (session.policy_ == MountPolicy::FSKIT_ONLY) {
        errno = ENOTSUP;
        return -1;
    }
    return MountNfs(session, volume, directory.string());
}

/**
 * @brief Detach the registered host under the session mutex.
 * @param session Driver registration owned by the platform session.
 * @param target Host mount directory or a supported Windows drive letter.
 * @return Zero on success, or -1 with errno set.
 */
int StopDriver(Session& session, const std::string& target) {
    /*
     * Only the exact active target may be detached by this volume.
     */
    std::error_code error;
    auto            directory = std::filesystem::canonical(target, error);
    if (!session.driver_ || error || directory != session.target_ ||
        target.find('\0') != target.npos) {
        errno = ENOENT;
        return -1;
    }

    return ::unmount(session.target_.c_str(), 0);
}

/**
 * @brief Refuse to force a different mount which has reused a directory.
 * @param session Published driver registration under its lifecycle lock.
 * @param target Original destination, never taken from the confirmation dialog.
 * @return Zero after detach, or -1 with errno set.
 */
int ForceStopDriver(Session& session, const std::string& target) {
    if (!session.driver_ || !session.identified_ || target.empty() || session.target_.empty()) {
        errno = ENOENT;
        return -1;
    }
    struct statfs* mounts = nullptr;
    const int      count  = getmntinfo_r_np(&mounts, MNT_NOWAIT);
    bool           same   = false;
    for (int i = 0; i < count; ++i) {
        if (session.target_ == mounts[i].f_mntonname) {
            same = std::memcmp(&mounts[i].f_fsid, &session.mount_id_, sizeof(fsid_t)) == 0;
            break;
        }
    }
    std::free(mounts);
    if (!same) {
        errno = ENOENT;
        return -1;
    }
    return ::unmount(session.target_.c_str(), MNT_FORCE);
}
#endif

}
