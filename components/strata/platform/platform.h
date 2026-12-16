/**
 * @file platform.h
 * @brief Private entry points for host mount drivers.
 */

#ifndef STRATA_PLATFORM_PLATFORM_H
#define STRATA_PLATFORM_PLATFORM_H

#include "features.h"

#include <string>

namespace XOS::Strata {

namespace Platform {
class MountTree;
struct Session;

/**
 * @brief Serve the volume on the calling thread until unmounted or a driver error occurs.
 * @param session Driver registration owned by the platform session.
 * @param volume Volume kept alive until the mount loop exits.
 * @param target Host mount directory or a supported Windows drive letter.
 * @return Zero on success, or -1 with errno set.
 * @details Keep the volume alive and use another thread to call StopDriver.
 */
[[nodiscard]] int RunDriver(Session& session, MountTree& volume, const std::string& target);

/**
 * @brief Request termination under the registration mutex on a second thread.
 * @param session Driver registration owned by the platform session.
 * @param target Host mount directory or a supported Windows drive letter.
 * @return Zero on success, or -1 with errno set.
 */
[[nodiscard]] int StopDriver(Session& session, const std::string& target);

#ifdef STRATA_MACOS_MOUNT
/**
 * @brief Revoke handles only on the mount whose identity the driver published.
 * @param session Live registration locked by the caller.
 * @param target Original driver destination.
 * @return Zero on success, or -1 with errno set.
 */
[[nodiscard]] int ForceStopDriver(Session& session, const std::string& target);
#endif
}

}

#endif
