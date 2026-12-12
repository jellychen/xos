/**
 * @file process.cc
 * @brief Validates process input and owns the results of native operations.
 */

#include "process.h"
#include "process-state.h"
#include "../files/util.h"
#include "../strings/utf8.h"

#include <utility>

namespace XOS::Common {

/**
 * @brief Initialize an empty process owner.
 */
Process::Process() noexcept = default;

/**
 * @brief Take ownership of a successfully launched child.
 * @param state Native child resources.
 */
Process::Process(std::unique_ptr<Detail::ProcessState> state) noexcept : state_(std::move(state)) {
}

/**
 * @brief Transfer the child and any cached result.
 * @param other Owner to move from.
 */
Process::Process(Process&& other) noexcept = default;

/**
 * @brief Detach the existing child before taking ownership of another.
 * @param other Owner to move from.
 * @return This owner.
 */
Process& Process::operator=(Process&& other) noexcept {
    if (this != &other) {
        Detach();
        state_ = std::move(other.state_);
    }
    return *this;
}

/**
 * @brief Release ownership of the tracked child.
 */
Process::~Process() {
    Detach();
}

/**
 * @brief Validate launch input and start the resolved executable.
 * @param executable Absolute or relative executable path.
 * @param arguments UTF-8 child arguments excluding argv[0].
 * @return Child owner or the reason launch failed.
 * @throws std::bad_alloc If launch storage cannot be allocated.
 */
Result<Process, std::error_code> Process::Launch(
    const std::filesystem::path&      executable,
    std::span<const std::string_view> arguments) {
    return LaunchConfigured(executable, arguments, nullptr);
}

/**
 * @brief Validate executable and arguments before starting the configured child.
 * @param executable Executable path, resolved before calling the native backend.
 * @param arguments UTF-8 arguments following the program name.
 * @param settings Optional prepared native launch configuration.
 * @return Child owner or the original error.
 */
Result<Process, std::error_code> Process::LaunchConfigured(
    const std::filesystem::path&         executable,
    std::span<const std::string_view>    arguments,
    const Detail::ProcessLaunchSettings* settings) {
    using LaunchResult = Result<Process, std::error_code>;
#ifdef COMMON_PORTABLE
    // Some hosted runtimes have filesystem paths but no current directory or absolute().
    (void)executable;
    (void)arguments;
    (void)settings;
    return LaunchResult::Failure(Detail::CheckProcessLaunch());
#else
    if (const auto error = Detail::CheckProcessLaunch()) {
        return LaunchResult::Failure(error);
    }
    if (!IsValidFilePath(executable)) {
        return LaunchResult::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    for (const auto argument : arguments) {
        if (argument.find('\0') != std::string_view::npos || !IsValidUtf8(argument)) {
            return LaunchResult::Failure(std::make_error_code(std::errc::invalid_argument));
        }
    }

    std::error_code error;
    const auto      absolute = std::filesystem::absolute(executable, error);
    if (error) {
        return LaunchResult::Failure(error);
    }

    auto state = std::make_unique<Detail::ProcessState>();
    if (const auto failure = Detail::LaunchNative(*state, absolute, arguments, settings)) {
        if (state->needs_reap_) {
            Detail::DetachNative(std::move(state));
        }
        return LaunchResult::Failure(failure);
    }
    return LaunchResult::Success(Process(std::move(state)));
#endif
}

/**
 * @brief Return the operating system's identifier for this process.
 * @return Current process identifier.
 */
Process::Id Process::CurrentId() noexcept {
    return Detail::CurrentNativeProcessId();
}

/**
 * @brief Determine whether a launched child's record is retained.
 * @return True while state is associated with this owner.
 */
bool Process::IsValid() const noexcept {
    return static_cast<bool>(state_);
}

/**
 * @brief Read the identifier assigned at launch.
 * @return Child identity or zero for an empty owner.
 */
Process::Id Process::GetId() const noexcept {
    return state_ ? state_->id_ : 0;
}

/**
 * @brief Observe exit without imposing a time limit.
 * @return Child exit status or a wait error.
 */
Result<Process::ExitStatus, std::error_code> Process::Wait() noexcept {
    return WaitImpl(std::nullopt);
}

/**
 * @brief Observe exit without waiting past the supplied deadline.
 * @param deadline Monotonic deadline for the wait.
 * @return Child exit status, timed_out or a native error.
 */
Result<Process::ExitStatus, std::error_code> Process::WaitUntil(Deadline deadline) noexcept {
    return WaitImpl(deadline);
}

/**
 * @brief Reuse cached statuses and update the cache only on successful observation.
 * @param deadline Time limit, or an empty value for an indefinite wait.
 * @return Exit status or a typed error.
 */
Result<Process::ExitStatus, std::error_code> Process::WaitImpl(
    std::optional<Deadline> deadline) noexcept {
    if (!state_) {
        return Detail::ProcessExitResult::Failure(
            std::make_error_code(std::errc::bad_file_descriptor));
    }
    if (state_->status_) {
        return Detail::ProcessExitResult::Success(*state_->status_);
    }
    if (state_->wait_error_) {
        return Detail::ProcessExitResult::Failure(state_->wait_error_);
    }
    auto result = Detail::WaitNative(*state_, deadline);
    if (result) {
        state_->status_ = result.GetValue();
    }
    return result;
}

/**
 * @brief Request termination only while the child is still owned and running.
 * @return Success for an already exited child, or a status from the native request.
 */
Result<void, std::error_code> Process::Terminate() noexcept {
    return SignalExit(true);
}

/**
 * @brief Request termination after confirming that the child is still owned.
 * @param force True for immediate termination, false for normal termination.
 * @return Success, an ownership error, or the native signaling error.
 */
Result<void, std::error_code> Process::SignalExit(bool force) noexcept {
    using TerminateResult = Result<void, std::error_code>;
    const auto observed   = WaitUntil(Deadline(Deadline::Clock::now()));
    if (observed) {
        return TerminateResult::Success();
    }
    if (observed.GetError() != std::errc::timed_out) {
        return TerminateResult::Failure(observed.GetError());
    }
    if (const auto error = Detail::TerminateNative(*state_, force)) {
        // A child can exit between the status probe and the native termination request.
        const auto finalStatus = WaitUntil(Deadline(Deadline::Clock::now()));
        if (!finalStatus) {
            return TerminateResult::Failure(error);
        }
    }
    return TerminateResult::Success();
}

/**
 * @brief Reset ownership without terminating the child.
 */
void Process::Detach() noexcept {
    if (state_) {
        Detail::DetachNative(std::move(state_));
    }
}

}  // namespace XOS::Common
