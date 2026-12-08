/**
 * @file process.h
 * @brief Provides native process creation, replacement, signalling and status operations.
 */

#ifndef NXR_OS_PROCESS_H
#define NXR_OS_PROCESS_H

#include "environment.h"
#include "process-info.h"
#include "result.h"

#include "common/path/path.h"

#include <cstdint>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace XOS::OS {

/**
 * @brief Child process ID and encoded native wait status.
 */
using WaitResult = std::pair<std::int64_t, int>;

/**
 * @brief Enumerate the processes visible to this caller without collecting detailed resources.
 * @return A snapshot sorted by PID. Protected processes may appear with only a PID.
 */
[[nodiscard]] Result<std::vector<ProcessInfo>> ListProcesses();

/**
 * @brief Read the accessible identity and resource fields for a single process.
 * @param pid Positive native process ID.
 * @return A process snapshot, a native error, or unsupported.
 */
[[nodiscard]] Result<ProcessInfo> GetProcessInfo(std::int64_t pid);

/**
 * @brief Read the accessible information for a process's current parent.
 * @param pid Positive native child process ID.
 * @return Parent process snapshot, an error when it has exited or is inaccessible, or unsupported.
 */
[[nodiscard]] Result<ProcessInfo> GetParentProcessInfo(std::int64_t pid);

/**
 * @brief Request unconditional termination of the process currently identified by a PID.
 * @param pid Positive native process ID. Group selectors are invalid.
 * @return Success once the OS accepts the request, or a native error. It does not wait for exit.
 * @details Normal process cleanup is bypassed. The PID can be reused after a process has exited.
 */
[[nodiscard]] Result<void> ForceTerminateProcess(std::int64_t pid) noexcept;

/**
 * @brief Fork the calling process (Python os.fork).
 * @return Child process ID in the parent, zero in the child, or an error.
 * @details In a multithreaded process, the child may call only async-signal-safe code until
 *          it replaces its process image. PosixSpawn() is suitable for launching from such hosts.
 */
[[nodiscard]] Result<std::int64_t> Fork() noexcept;

/**
 * @brief Terminate the current process immediately (Python os._exit).
 * @param status Exit status passed to the OS. No C++ destructors run.
 */
[[noreturn]] void Exit(int status) noexcept;

/**
 * @brief Launch a POSIX executable and return a caller-owned child PID (Python os.posix_spawn).
 * @param executable Program path.
 * @param arguments Null-free argument strings including a nonempty argv[0].
 * @param environment Explicit child environment, or null to inherit the live environment.
 * @return Child process ID or an error. The caller is responsible for waiting for the child.
 */
[[nodiscard]] Result<std::int64_t> PosixSpawn(
    XOS::Common::Path::PathView       executable,
    std::span<const std::string_view> arguments,
    const Environment*                environment = nullptr);

/**
 * @brief Spawn a POSIX program searched using the calling process's PATH (Python os.posix_spawnp).
 * @param executable Program name or path.
 * @param arguments Null-free argument strings including a nonempty argv[0].
 * @param environment Explicit child environment, or null to inherit the live environment.
 * @return Child process ID or an error. The caller is responsible for waiting for the child.
 */
[[nodiscard]] Result<std::int64_t> PosixSpawnP(
    XOS::Common::Path::PathView       executable,
    std::span<const std::string_view> arguments,
    const Environment*                environment = nullptr);

/**
 * @brief Replace the current process image with a program (Python os.execv).
 * @param executable Program path.
 * @param arguments Null-free argument strings including a nonempty argv[0].
 * @return Error if the process image could not be replaced.
 * @details Argument construction allocates. Use PosixSpawn() to launch a child in a threaded host.
 */
[[nodiscard]] Result<void> ExecV(
    XOS::Common::Path::PathView       executable,
    std::span<const std::string_view> arguments);

/**
 * @brief Replace the process image and supply a new environment (Python os.execve).
 * @param executable Program path.
 * @param arguments Null-free argument strings including a nonempty argv[0].
 * @param environment Environment to supply to the new process image.
 * @return Error if the process image could not be replaced.
 */
[[nodiscard]] Result<void> ExecVe(
    XOS::Common::Path::PathView       executable,
    std::span<const std::string_view> arguments,
    const Environment&                environment);

/**
 * @brief Search the live PATH and replace the current process image (Python os.execvp).
 * @param executable Program name or path.
 * @param arguments Null-free argument strings including a nonempty argv[0].
 * @return Error if the process image could not be replaced.
 */
[[nodiscard]] Result<void> ExecVp(
    XOS::Common::Path::PathView       executable,
    std::span<const std::string_view> arguments);

/**
 * @brief Search the supplied PATH and replace the process image (Python os.execvpe).
 * @param executable Program name or path.
 * @param arguments Null-free argument strings including a nonempty argv[0].
 * @param environment Environment to search and pass to the new process image.
 * @return Error if the process image could not be replaced.
 */
[[nodiscard]] Result<void> ExecVpe(
    XOS::Common::Path::PathView       executable,
    std::span<const std::string_view> arguments,
    const Environment&                environment);

/**
 * @brief Wait for a selected child (Python os.waitpid).
 * @param pid Native process selector. Positive values specify a child, minus one means any child.
 * @param options Native W* flags, or zero for a blocking wait.
 * @return Child ID and encoded status, {0, 0} for WNOHANG without a state change, or an error.
 */
[[nodiscard]] Result<WaitResult> WaitPid(std::int64_t pid, int options = 0) noexcept;

/**
 * @brief Wait for a child process (Python os.wait).
 * @return Child ID and encoded status, or an error.
 */
[[nodiscard]] inline Result<WaitResult> Wait() noexcept {
    return WaitPid(-1);
}

/**
 * @brief Decode a wait status as an exit code or negative terminating signal.
 * @param status Encoded status returned by WaitPid().
 * @return Exit code, negative signal, or an error for a nonterminal status.
 */
[[nodiscard]] Result<int> WaitStatusToExitCode(int status) noexcept;

/**
 * @brief Send a signal to a process (Python os.kill).
 * @param pid PID or native POSIX process selector.
 * @param signal Native signal number. Zero checks whether the selection can be signalled.
 * @return Success or an error.
 */
[[nodiscard]] Result<void> Kill(std::int64_t pid, int signal) noexcept;

/**
 * @brief Send a signal to a POSIX process group (Python os.killpg).
 * @param group Group ID, or zero for the calling process's group.
 * @param signal Native signal number.
 * @return Success or an error.
 */
[[nodiscard]] Result<void> KillPg(std::int64_t group, int signal) noexcept;

/**
 * @brief Execute a command through the native shell (Python os.system).
 * @param command Shell command without embedded NUL bytes.
 * @return Native shell status or an error.
 */
[[nodiscard]] Result<int> System(std::string_view command);

}  // namespace XOS::OS

#endif  // NXR_OS_PROCESS_H
