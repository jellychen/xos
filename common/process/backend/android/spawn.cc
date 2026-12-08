/**
 * @file spawn.cc
 * @brief Distinguishes fork success from exec failure on Android.
 */

#include "../posix/native-child.h"

namespace XOS::Common::Detail {

/**
 * @brief Report exec failure explicitly because Bionic's posix_spawn can return a child PID.
 * @param child Receives the PID when fork succeeds.
 * @param program Validated absolute executable path.
 * @param argv Null-terminated array of prepared arguments.
 * @param environment Null-terminated environment.
 * @param settings Optional working directory and child stream descriptors.
 * @return Zero on successful exec or the native setup error.
 */
int SpawnNativeChild(
    pid_t& child,
    const char* program,
    char* const argv[],
    char* const environment[],
    const ProcessLaunchSettings* settings) noexcept {
    return ForkExecChild(child, program, argv, environment, settings);
}

}  // namespace XOS::Common::Detail
