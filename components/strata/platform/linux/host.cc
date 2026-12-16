/**
 * @file host.cc
 * @brief Reports Linux mount targets for the configured host driver.
 */

#include "../platform.h"

#ifdef STRATA_HAS_FUSE
#include "../session.h"

#include <cerrno>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace XOS::Strata::Platform {

/**
 * @brief Report compiled mount support independently of runtime driver availability.
 * @return Driver features compiled into this build.
 */
Features Capabilities() noexcept {
#ifdef STRATA_HAS_FUSE
    return {true, false};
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

    /*
     * Pass the mountpoint as one argument after the option terminator, without a shell.
     */
    char  binary[]    = "fusermount3";
    char  flag[]      = "-u";
    char  separator[] = "--";
    char* args[]      = {binary, flag, separator, const_cast<char*>(target.c_str()), nullptr};

    /*
     * Wait for the actual helper result rather than just a successful process launch.
     */
    pid_t child = 0;
    int   error = posix_spawnp(&child, binary, nullptr, nullptr, args, environ);
    if (error) {
        errno = error;
        return -1;
    }

    /*
     * Restart an interrupted wait without spawning a second unmount request.
     */
    int status = 0;
    while (waitpid(child, &status, 0) < 0) {
        if (errno != EINTR) {
            return -1;
        }
    }

    if (!WIFEXITED(status) || WEXITSTATUS(status)) {
        errno = EBUSY;
        return -1;
    }

    return 0;
}
#endif

}
