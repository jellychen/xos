/**
 * @file process-state.h
 * @brief Private process resources and platform method contracts.
 */

#ifndef COMMON_PROCESS_PROCESS_STATE_H
#define COMMON_PROCESS_PROCESS_STATE_H

#include "process.h"

namespace XOS::Common::Detail {

struct ProcessLaunchSettings;

/**
 * @brief Holds child identity, native resources and the cached exit result.
 */
struct ProcessState {
    /**
     * @brief Child identifier assigned at launch.
     */
    Process::Id id_ = 0;
    /**
     * @brief Windows process handle.
     */
    std::uintptr_t handle_ = 0;
    /**
     * @brief Linux pidfd, if supported.
     */
    int readiness_fd_ = -1;
    /**
     * @brief True while a POSIX child needs waitpid.
     */
    bool needs_reap_ = false;
    /**
     * @brief Completed status for repeated waits.
     */
    std::optional<Process::ExitStatus> status_;
    /**
     * @brief Terminal loss of POSIX wait ownership.
     */
    std::error_code wait_error_;
    /**
     * @brief Intrusive queue link for detached children.
     */
    std::unique_ptr<ProcessState> reap_next_;
};

/**
 * @brief Result of native process startup or an exit observation.
 */
using ProcessExitResult = Result<Process::ExitStatus, std::error_code>;

/**
 * @brief Check whether a native launch API is available on this host.
 * @return Empty status or operation_not_supported.
 */
[[nodiscard]] std::error_code CheckProcessLaunch() noexcept;

/**
 * @brief Locate the native command interpreter for an explicit shell launch.
 * @return Absolute shell path or a native or unsupported-operation error.
 */
[[nodiscard]] Result<std::filesystem::path, std::error_code> ProcessShellExecutable();

/**
 * @brief Initialize child resources after starting the executable.
 * @param state Empty state reserved by the caller before launch.
 * @param executable Validated absolute target path.
 * @param arguments Validated UTF-8 arguments after argv[0].
 * @param settings Prepared child configuration, or null for standard inheritance.
 * @return Empty status or the native launch error.
 * @details On failure, a POSIX child with needs_reap_ set is still owned by the caller.
 */
[[nodiscard]] std::error_code LaunchNative(
    ProcessState&                     state,
    const std::filesystem::path&      executable,
    std::span<const std::string_view> arguments,
    const ProcessLaunchSettings*      settings);

/**
 * @brief Observe exit using the platform clock and process wait primitive.
 * @param state Owned child state with no cached exit result.
 * @param deadline Optional deadline for a bounded wait.
 * @return Exit status, timed_out or a native wait error.
 */
[[nodiscard]] ProcessExitResult WaitNative(
    ProcessState&           state,
    std::optional<Deadline> deadline) noexcept;

/**
 * @brief Request termination through the native child handle or exclusively reaped PID.
 * @param state Owned child state with no observed exit.
 * @param force True for immediate termination, false for the platform's normal signal.
 * @return Empty status or a native error.
 */
[[nodiscard]] std::error_code TerminateNative(const ProcessState& state, bool force) noexcept;

/**
 * @brief Close native resources or transfer an unfinished POSIX child to its reaper.
 * @param state Owned child state.
 */
void DetachNative(std::unique_ptr<ProcessState> state) noexcept;

/**
 * @brief Read the host process identifier.
 * @return Current native identifier.
 */
[[nodiscard]] Process::Id CurrentNativeProcessId() noexcept;

}  // namespace XOS::Common::Detail

#endif  // COMMON_PROCESS_PROCESS_STATE_H
