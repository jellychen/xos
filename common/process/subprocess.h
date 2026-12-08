/**
 * @file subprocess.h
 * @brief Starts and communicates with child processes through standard streams.
 */

#ifndef COMMON_PROCESS_SUBPROCESS_H
#define COMMON_PROCESS_SUBPROCESS_H

#include "subprocess-error.h"
#include "subprocess-run-options.h"

namespace XOS::Common::Subprocess {

namespace Detail {
struct PopenState;
}

/**
 * @brief Owns a child process and the parent sides of any requested standard stream pipes.
 * @details Operations on one instance must be serialized. Destruction closes the pipes and
 *          releases the child to the underlying Process owner for independent cleanup.
 */
class Popen final {
public:

    /**
     * @brief Start an executable with standard stream and environment options.
     * @param executable Path or program name. A bare name is searched on PATH.
     * @param arguments UTF-8 arguments after the executable name.
     * @param options Borrowed configuration, needed only during launch.
     * @return Started child or a launch, validation or unsupported-operation error.
     */
    [[nodiscard]] static Result<Popen, std::error_code> Start(
        const std::filesystem::path&      executable,
        std::span<const std::string_view> arguments = {},
        const Options&                    options   = {});

    /**
     * @brief Start an explicit command through the platform shell.
     * @param command Trusted UTF-8 shell source with native quoting and expansion rules.
     * @param options Borrowed child options.
     * @return Started shell or the reason launch failed.
     */
    [[nodiscard]] static Result<Popen, std::error_code> StartShell(
        std::string_view command,
        const Options&   options = {});

    /**
     * @brief Transfer the child and all communication state.
     * @param other Child owner to consume.
     */
    Popen(Popen&& other) noexcept;

    /**
     * @brief Release this child and take ownership of another.
     * @param other Child owner to consume.
     * @return This owner.
     */
    Popen& operator=(Popen&& other) noexcept;

    /**
     * @brief Close standard stream pipes and release the underlying process owner.
     */
    ~Popen();

    /**
     * @brief Access the child's native identifier.
     * @return Child ID, or zero after transfer.
     */
    [[nodiscard]] Process::Id GetId() const noexcept;

    /**
     * @brief Check whether the child has completed without blocking.
     * @return Final status, empty status for a running child, or an observation error.
     */
    [[nodiscard]] Result<std::optional<Process::ExitStatus>, std::error_code> Poll() noexcept;

    /**
     * @brief Wait for the child to exit without draining its pipes.
     * @param deadline Optional absolute deadline.
     * @return Exit status, timed_out, or a native error.
     * @details Use Communicate when the child can block on a full output pipe.
     */
    [[nodiscard]] Result<Process::ExitStatus, std::error_code> Wait(
        std::optional<Deadline> deadline = {}) noexcept;

    /**
     * @brief Request immediate native termination.
     * @return Empty status on success or the native error.
     */
    [[nodiscard]] Result<void, std::error_code> Kill() noexcept;

    /**
     * @brief Request normal child termination.
     * @return Empty status on acceptance or a native error.
     * @details Sends SIGTERM on POSIX and uses TerminateProcess on Windows.
     */
    [[nodiscard]] Result<void, std::error_code> Terminate() noexcept;

    /**
     * @brief Read available bytes from the parent stdout pipe.
     * @param output Borrowed destination.
     * @return Bytes read, zero for EOF or empty output, or a nonblocking I/O error.
     */
    [[nodiscard]] Result<std::size_t, std::error_code> ReadStdout(std::span<char> output) noexcept;

    /**
     * @brief Read available bytes from the parent stderr pipe.
     * @param output Borrowed destination.
     * @return Bytes read, zero for EOF or empty output, or a nonblocking I/O error.
     */
    [[nodiscard]] Result<std::size_t, std::error_code> ReadStderr(std::span<char> output) noexcept;

    /**
     * @brief Send bytes to the parent stdin pipe without blocking.
     * @param input Borrowed bytes.
     * @return Bytes accepted or a nonblocking I/O error.
     */
    [[nodiscard]] Result<std::size_t, std::error_code> WriteStdin(std::string_view input) noexcept;

    /**
     * @brief Close the parent stdin endpoint so the child can observe EOF.
     */
    void CloseStdin() noexcept;

    /**
     * @brief Write input while draining both output streams, then wait for child completion.
     * @param input Optional bytes to send through the configured stdin pipe on the first call.
     * @param deadline Optional absolute deadline.
     * @return Completed status and capture, or a launch, I/O or timeout error.
     * @details On timeout the child remains owned and buffered data is retained. Retry without
     *          input to resume communication. The first call owns a copy of pending input.
     */
    [[nodiscard]] Result<CompletedProcess, std::error_code> Communicate(
        std::optional<std::string_view> input    = {},
        std::optional<Deadline>         deadline = {});

private:

    /**
     * @brief Adopt initialized native child resources and pipe state.
     * @param state State to own.
     */
    explicit Popen(std::unique_ptr<Detail::PopenState> state) noexcept;

    friend Result<CompletedProcess, RunError>
    Run(const std::filesystem::path&, std::span<const std::string_view>, const RunOptions&);

    friend Result<CompletedProcess, RunError> RunShell(std::string_view, const RunOptions&);

    /**
     * @brief Prepare standard descriptors and launch the selected program or shell.
     * @param executable Path or name of the program to launch.
     * @param arguments Borrowed direct execution arguments.
     * @param options Borrowed child options.
     * @param command Shell command or no value for direct execution.
     * @return Child owner or typed failure.
     */
    [[nodiscard]] static Result<Popen, std::error_code> StartConfigured(
        const std::filesystem::path&      executable,
        std::span<const std::string_view> arguments,
        const Options&                    options,
        std::optional<std::string_view>   command);

    /**
     * @brief Run and reap a direct or shell child.
     * @param executable Path or name for direct execution.
     * @param arguments Borrowed direct execution arguments.
     * @param options Borrowed run options.
     * @param command Shell command or no value for direct execution.
     * @return Completed result or structured failure.
     */
    [[nodiscard]] static Result<CompletedProcess, RunError> RunConfigured(
        const std::filesystem::path&      executable,
        std::span<const std::string_view> arguments,
        const RunOptions&                 options,
        std::optional<std::string_view>   command);

    /**
     * @brief Owns process resources, endpoints, and retained communication buffers.
     */
    std::unique_ptr<Detail::PopenState> state_;
};

/**
 * @brief Run and collect a child, terminating and waiting for it on a communication timeout.
 * @param executable Path or program name.
 * @param arguments UTF-8 arguments following the executable.
 * @param options Launch, input, capture and timeout settings borrowed for this call.
 * @return Completed process, or a typed failure carrying any captured output.
 */
[[nodiscard]] Result<CompletedProcess, RunError> Run(
    const std::filesystem::path&      executable,
    std::span<const std::string_view> arguments = {},
    const RunOptions&                 options   = {});

/**
 * @brief Execute and wait for an explicit shell command.
 * @param command Trusted UTF-8 shell source.
 * @param options Borrowed launch, capture and timeout options.
 * @return Completed shell process or a structured failure.
 */
[[nodiscard]] Result<CompletedProcess, RunError> RunShell(
    std::string_view  command,
    const RunOptions& options = {});

/**
 * @brief Run a command and return its numeric exit code.
 * @param executable Path or program name.
 * @param arguments Child arguments.
 * @param options Run configuration.
 * @return Numeric exit code or a launch, communication or timeout failure.
 */
[[nodiscard]] Result<std::int64_t, RunError> Call(
    const std::filesystem::path&      executable,
    std::span<const std::string_view> arguments = {},
    const RunOptions&                 options   = {});

/**
 * @brief Run a command whose exit code must be zero.
 * @param executable Path or program name.
 * @param arguments Child arguments.
 * @param options Run configuration.
 * @return Zero or a failure.
 */
[[nodiscard]] Result<std::int64_t, RunError> CheckCall(
    const std::filesystem::path&      executable,
    std::span<const std::string_view> arguments = {},
    const RunOptions&                 options   = {});

/**
 * @brief Return stdout bytes from a command whose exit code must be zero.
 * @param executable Path or program name.
 * @param arguments Child arguments.
 * @param options Run configuration. Standard output must use the default redirect.
 * @return Owned stdout bytes or a failure with available captured output.
 */
[[nodiscard]] Result<std::string, RunError> CheckOutput(
    const std::filesystem::path&      executable,
    std::span<const std::string_view> arguments = {},
    const RunOptions&                 options   = {});

}  // namespace XOS::Common::Subprocess

#endif  // COMMON_PROCESS_SUBPROCESS_H
