/**
 * @file host.cc
 * @brief Reports Windows mount targets for the configured host driver.
 */

#include "../platform.h"

#ifdef STRATA_HAS_FUSE
#include "../session.h"

#include <cerrno>
#include <fuse.h>
#endif

namespace XOS::Strata::Platform {

/**
 * @brief Report compiled mount support independently of runtime driver availability.
 * @return Driver features compiled into this build.
 */
Features Capabilities() noexcept {
#if defined(STRATA_HAS_DOKAN) || defined(STRATA_HAS_FUSE)
    return {true, true};
#else
    return {};
#endif
}

#ifdef STRATA_HAS_FUSE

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
    if (!session.driver_ || target != session.target_) {
        errno = ENOENT;
        return -1;
    }

    fuse_exit(static_cast<fuse*>(session.driver_));
    return 0;
}
#endif

}
