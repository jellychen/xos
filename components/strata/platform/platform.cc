/**
 * @file platform.cc
 * @brief Shared host capacity query and unsupported mount behavior.
 */

#include "platform.h"

#include "storage.h"

#include <algorithm>
#include <cerrno>

namespace XOS::Strata::Platform {

/**
 * @brief Query host space available to this user near the backing file.
 * @param file Host path to the single volume container.
 * @param bytes Receives the available host bytes.
 * @return Zero on success, or -1 with errno set.
 */
int Available(const std::filesystem::path& file, std::int64_t& bytes) {
    std::error_code error;
    auto            space = std::filesystem::space(file.parent_path(), error);
    if (error) {
        errno = error.default_error_condition().value();
        return -1;
    }

    bytes = std::min<std::uintmax_t>(space.available, INT64_MAX);
    return 0;
}
#if !defined(STRATA_HAS_KEYCHAIN) || !defined(STRATA_HAS_OPENSSL)

/**
 * @brief Open a scoped native secret provider when available.
 * @param scope Stable unique name dedicated to this volume.
 * @return Owned provider to delete after closing the volume, or null with errno set.
 */
KeyStore* OpenKeyStore([[maybe_unused]] const std::string& scope) {
    errno = ENOTSUP;
    return {};
}
#endif
#if !defined(STRATA_HAS_FUSE) && !defined(STRATA_MACOS_MOUNT) && !defined(STRATA_HAS_DOKAN)

/**
 * @brief Serve the volume on the calling thread until unmounted or a driver error occurs.
 * @param session Driver registration owned by the platform session.
 * @param volume Volume kept alive until the mount loop exits.
 * @param target Host mount directory or a supported Windows drive letter.
 * @return Zero on success, or -1 with errno set.
 * @details Keep the volume alive and use another thread to call StopDriver.
 */
int RunDriver(
    [[maybe_unused]] Session&           session,
    [[maybe_unused]] MountTree&         volume,
    [[maybe_unused]] const std::string& target) {
    errno = ENOTSUP;
    return -1;
}

/**
 * @brief Request termination of a matching foreground mount from a second thread.
 * @param session Driver registration owned by the platform session.
 * @param target Host mount directory or a supported Windows drive letter.
 * @return Zero on success, or -1 with errno set.
 */
int StopDriver([[maybe_unused]] Session& session, [[maybe_unused]] const std::string& target) {
    errno = ENOTSUP;
    return -1;
}
#endif
}
