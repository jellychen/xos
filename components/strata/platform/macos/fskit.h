/**
 * @file fskit.h
 * @brief FSKit mounting through macFUSE's user-space extension.
 */

#ifndef STRATA_PLATFORM_MACOS_FSKIT_H
#define STRATA_PLATFORM_MACOS_FSKIT_H

#include "../platform.h"

#include <cerrno>

namespace XOS::Strata::Platform {

/**
 * @brief Query enabled macFUSE FSKit modules without requiring FSKit on older hosts.
 * @return True for an installed and enabled bridge on a compatible system.
 */
[[nodiscard]] bool FsKitEnabled() noexcept;

/**
 * @brief Permit a second driver only when the selected extension cannot start.
 * @param error Saved errno from a failed FSKit mount.
 * @return False on permission, target, resource and active driver errors.
 */
[[nodiscard]] inline bool CanFallbackToNfs(int error) noexcept {
    return error == ENOTSUP || error == EOPNOTSUPP || error == ENODEV || error == ENXIO ||
           error == ENOSYS || error == ENOENT;
}

/**
 * @brief Start the foreground FUSE loop explicitly using the FSKit backend.
 * @param session Registration kept alive until unmount.
 * @param volume Open volume borrowed by the driver.
 * @param target Absolute mount directory.
 * @return Zero after clean shutdown or minus one with errno set.
 */
[[nodiscard]] int MountFsKit(Session& session, MountTree& volume, const std::string& target);

}

#endif
