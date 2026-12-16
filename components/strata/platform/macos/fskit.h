/**
 * @file fskit.h
 * @brief Native Apple FSKit mounting with a local NFSv3 fallback.
 */

#ifndef STRATA_PLATFORM_MACOS_FSKIT_H
#define STRATA_PLATFORM_MACOS_FSKIT_H

#include "../platform.h"

#include <cerrno>

namespace XOS::Strata::Platform {

/**
 * @brief Query the containing application's enabled native FSKit module.
 * @return True for an installed and enabled module on a compatible system.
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
 * @brief Serve the signed FSKit module on the existing mounted namespace.
 * @param session Registration kept alive until unmount.
 * @param volume Open volume borrowed by the driver.
 * @param target Absolute mount directory.
 * @return Zero after clean shutdown or minus one with errno set.
 */
[[nodiscard]] int MountFsKit(Session& session, MountTree& volume, const std::string& target);

}

#endif
