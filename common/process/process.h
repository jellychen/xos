/**
 * @file process.h
 * @brief Launches and manages an owned child process.
 */

#ifndef COMMON_PROCESS_PROCESS_H
#define COMMON_PROCESS_PROCESS_H

#include "../time/deadline.h"
#include "../types/result.h"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <system_error>

namespace XOS::Common {
namespace Detail {
struct ProcessLaunchSettings;
struct ProcessState;
}

namespace Subprocess {
class Popen;
}

/**
 * @brief Movable owner of a child process and its exit status.
 * @details Synchronize operations on the same object externally. On POSIX this object owns
 *          reaping of its child. Keep SIGCHLD waitable and leave the child's status for this
 *          object or its reaper. Dropping ownership leaves the child running.
 */
class Process final {
public:

    /**
     * @brief Portable numeric process identifier for diagnostics and correlation.
     */
    using Id = std::uint64_t;

    /**
     * @brief Distinguishes normal exit codes from native POSIX signal numbers.
     */
    enum class ExitKind {
        /**
         * @brief Process returned a native exit code. Windows reports termination this way.
         */
        EXITED,
        /**
         * @brief Process died due to a POSIX signal.
         */
        SIGNALED,
    };

    /**
     * @brief Observable outcome of a completed child process.
     */
    struct ExitStatus {
        /**
         * @brief Identifies how to interpret code_.
         */
        ExitKind kind_;
        /**
         * @brief Unsigned exit code or positive POSIX signal number.
         */
        std::uint32_t code_;
    };

    /**
     * @brief Construct an empty process owner.
     */
    Process() noexcept;

    /**
     * @brief Transfer ownership and leave the source empty.
     * @param other Owner to move from.
     */
    Process(Process&& other) noexcept;

    /**
     * @brief Transfer ownership after detaching any currently owned child.
     * @param other Owner to move from.
     * @return This owner.
     */
    Process& operator=(Process&& other) noexcept;

    /**
     * @brief Release process ownership and arrange for POSIX reaping if needed.
     */
    ~Process();

    /**
     * @brief Launch the specified executable directly with the host environment.
     * @param executable Absolute or relative path to the executable. A relative path is resolved
     *                   against the current working directory.
     * @param arguments UTF-8 arguments after argv[0]. Empty arguments are preserved.
     * @return Child owner, operation_not_supported for an unavailable launch API, or an error.
     * @throws std::bad_alloc If path, argument or process state allocation fails.
     * @details POSIX inherits descriptors without FD_CLOEXEC. Windows uses the conventional
     *          Microsoft C runtime argument quoting and starts with handle inheritance disabled.
     *          On POSIX, synchronize launch with mutations to the process-wide environment.
     */
    [[nodiscard]] static Result<Process, std::error_code> Launch(
        const std::filesystem::path&      executable,
        std::span<const std::string_view> arguments = {});

    /**
     * @brief Obtain the calling process's identifier on this platform.
     * @return Positive native identifier, or zero on a platform without process identifiers.
     */
    [[nodiscard]] static Id CurrentId() noexcept;

    /**
     * @brief Check whether this object retains a launched child's record.
     * @return True after launch and until detachment or transfer.
     */
    [[nodiscard]] bool IsValid() const noexcept;

    /**
     * @brief Read the identifier assigned at launch.
     * @return Child identifier, or zero for an empty owner.
     */
    [[nodiscard]] Id GetId() const noexcept;

    /**
     * @brief Wait until the child exits and cache its result.
     * @return Exit status, or a native or invalid-handle error. Repeated calls reuse the result.
     */
    [[nodiscard]] Result<ExitStatus, std::error_code> Wait() noexcept;

    /**
     * @brief Wait for exit up to a steady-clock deadline.
     * @param deadline Latest instant at which to wait. A past deadline probes without blocking.
     * @return Exit status, timed_out for a running child, or a native or invalid-handle error.
     */
    [[nodiscard]] Result<ExitStatus, std::error_code> WaitUntil(Deadline deadline) noexcept;

    /**
     * @brief Request immediate termination of the owned child using the native process API.
     * @return Success for an accepted request or a child already observed to have exited.
     * @details This call does not wait for exit. Use Wait() or WaitUntil() to observe completion.
     */
    [[nodiscard]] Result<void, std::error_code> Terminate() noexcept;

    /**
     * @brief Reset this owner and arrange for independent reaping of an unfinished POSIX child.
     */
    void Detach() noexcept;

private:

    friend class Subprocess::Popen;

    /**
     * @brief Signal the owned child after confirming its wait ownership.
     * @param force True for immediate termination, false for normal termination.
     * @return Empty status on success or the first native error.
     */
    [[nodiscard]] Result<void, std::error_code> SignalExit(bool force) noexcept;

    /**
     * @brief Start the child with validated options prepared by the subprocess layer.
     * @param executable Path resolved to an absolute executable before native launch.
     * @param arguments UTF-8 arguments after the program name.
     * @param settings Optional prepared environment, directory and standard stream endpoints.
     * @return Child owner or the reason launch failed.
     */
    [[nodiscard]] static Result<Process, std::error_code> LaunchConfigured(
        const std::filesystem::path&         executable,
        std::span<const std::string_view>    arguments,
        const Detail::ProcessLaunchSettings* settings);

    /**
     * @brief Adopt a successfully initialized child state.
     * @param state Native child and its tracking state.
     */
    explicit Process(std::unique_ptr<Detail::ProcessState> state) noexcept;

    /**
     * @brief Observe exit through the platform backend and cache any completed result.
     * @param deadline Optional time limit, or an empty value for an indefinite wait.
     * @return Cached or newly observed status, or a typed error.
     */
    [[nodiscard]] Result<ExitStatus, std::error_code> WaitImpl(
        std::optional<Deadline> deadline) noexcept;

    /**
     * @brief Exclusive process state transferred to the reaper on POSIX detachment.
     */
    std::unique_ptr<Detail::ProcessState> state_;
};

}  // namespace XOS::Common

#endif  // COMMON_PROCESS_PROCESS_H
