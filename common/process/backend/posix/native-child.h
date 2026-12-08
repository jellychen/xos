/**
 * @file native-child.h
 * @brief Declares platform hooks used by the shared POSIX process owner.
 */

#ifndef COMMON_PROCESS_BACKEND_POSIX_NATIVE_CHILD_H
#define COMMON_PROCESS_BACKEND_POSIX_NATIVE_CHILD_H

#include <sys/types.h>

namespace XOS::Common::Detail {

struct ProcessLaunchSettings;

/**
 * @brief Borrow the native environment array used to start a child.
 * @return Environment entries or null if no array is available.
 */
[[nodiscard]] char** GetNativeProcessEnvironment() noexcept;

/**
 * @brief Start the validated executable and normalize the child ownership result.
 * @param child Receives the PID when a child exists and must be reaped, including after an
 *              Android exec failure. It must initially be negative.
 * @param program Absolute executable path.
 * @param argv Null-terminated argument array prepared by the POSIX owner.
 * @param environment Null-terminated environment array.
 * @param settings Optional working directory and child stream descriptors.
 * @return Zero on success or a native errno value.
 */
[[nodiscard]] int SpawnNativeChild(
    pid_t&                       child,
    const char*                  program,
    char* const                  argv[],
    char* const                  environment[],
    const ProcessLaunchSettings* settings) noexcept;

/**
 * @brief Use fork and an exec status pipe when native spawning cannot express the options.
 * @param child Receives the PID when a child was created, even after an exec failure.
 * @param program Absolute executable path.
 * @param argv Prepared null-terminated child argument array.
 * @param environment Prepared null-terminated child environment.
 * @param settings Optional working directory and child stream descriptors.
 * @return Zero or native errno from pipe, fork, child setup, or exec.
 */
[[nodiscard]] int ForkExecChild(
    pid_t&                       child,
    const char*                  program,
    char* const                  argv[],
    char* const                  environment[],
    const ProcessLaunchSettings* settings) noexcept;

/**
 * @brief Acquire a readiness descriptor if the platform and kernel provide one.
 * @param child PID still owned by the caller.
 * @return Close-on-exec descriptor, or minus one for the waitpid fallback.
 */
[[nodiscard]] int OpenProcessReadiness(pid_t child) noexcept;

}  // namespace XOS::Common::Detail

#endif  // COMMON_PROCESS_BACKEND_POSIX_NATIVE_CHILD_H
