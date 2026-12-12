/**
 * @file spawn.cc
 * @brief Starts children on POSIX hosts with a native posix_spawn implementation.
 */

#include "native-child.h"
#include "../../process-state.h"

#if __has_include(<spawn.h>)
#include <spawn.h>
#endif

namespace XOS::Common::Detail {

/**
 * @brief Resolve the standard POSIX shell without searching the working directory or PATH.
 * @return Absolute POSIX shell path.
 */
Result<std::filesystem::path, std::error_code> ProcessShellExecutable() {
    return Result<std::filesystem::path, std::error_code>::Success("/bin/sh");
}

/**
 * @brief Start the child without taking ownership of a PID returned after an error.
 * @param child Receives the child PID on success.
 * @param program Absolute executable path.
 * @param argv Null-terminated prepared argument array.
 * @param environment Null-terminated child environment.
 * @param settings Optional working directory and child stream descriptors.
 * @return Zero on success or a native errno value.
 */
int SpawnNativeChild(
    pid_t&                       child,
    const char*                  program,
    char* const                  argv[],
    char* const                  environment[],
    const ProcessLaunchSettings* settings) noexcept {
#if __has_include(<spawn.h>)
    if (settings) {
        return ForkExecChild(child, program, argv, environment, settings);
    }
    pid_t      spawned = -1;
    const auto error   = posix_spawn(&spawned, program, nullptr, nullptr, argv, environment);
    if (error == 0) {
        child = spawned;
    }
    return error;
#else
    return ForkExecChild(child, program, argv, environment, settings);
#endif
}

}  // namespace XOS::Common::Detail
