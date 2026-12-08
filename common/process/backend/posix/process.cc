/**
 * @file process.cc
 * @brief Coordinates POSIX child arguments, waiting and detached reaping.
 */

#include "native-child.h"
#include "pipe-descriptors.h"
#include "../../launch-settings.h"
#include "../../process-state.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <limits>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <poll.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

namespace XOS::Common::Detail {
namespace {

/**
 * @brief Owns detached POSIX children until the kernel reports their exit.
 * @details One process-lifetime worker scans only specifically owned children and sleeps
 *          without polling while the list is empty.
 */
class ProcessReaper final {
public:

    /**
     * @brief Start the reaper before allowing any launch to succeed.
     * @throws std::system_error If the worker cannot be started.
     */
    ProcessReaper() : worker_([this] { Run(); }) {
    }

    /**
     * @brief Transfer an unreaped child without allocating or waiting for its exit.
     * @param child Child's preallocated state.
     */
    void Adopt(std::unique_ptr<ProcessState> child) noexcept {
        {
            const std::lock_guard lock(mutex_);
            child->reap_next_ = std::move(children_);
            children_         = std::move(child);
        }
        changed_.notify_one();
    }

private:

    /**
     * @brief Collect only registered children while preserving unrelated wait statuses.
     */
    [[noreturn]] void Run() noexcept {
        const auto       interval = std::chrono::milliseconds(20);
        std::unique_lock lock(mutex_);
        for (;;) {
            changed_.wait(lock, [this] { return children_ != nullptr; });
            auto* slot = &children_;
            while (*slot) {
                int        status = 0;
                const auto child  = static_cast<pid_t>((*slot)->id_);
                const auto reaped = waitpid(child, &status, WNOHANG);
                if ((reaped == child && (WIFEXITED(status) || WIFSIGNALED(status))) ||
                    (reaped < 0 && errno == ECHILD)) {
                    auto finished = std::move(*slot);
                    *slot         = std::move(finished->reap_next_);
                } else {
                    slot = &(*slot)->reap_next_;
                }
            }
            if (children_) {
                changed_.wait_for(lock, interval);
            }
        }
    }

    /**
     * @brief Serializes access to the intrusive list of detached children.
     */
    std::mutex mutex_;

    /**
     * @brief Wakes the reaper when new children become eligible for collection.
     */
    std::condition_variable changed_;

    /**
     * @brief Owns the head of the list of detached children awaiting reaping.
     */
    std::unique_ptr<ProcessState> children_;

    /**
     * @brief Process-lifetime worker that collects only adopted child processes.
     */
    std::thread worker_;
};

/**
 * @brief Access the reaper initialized before spawning any child.
 * @return Process-lifetime worker, kept alive through destruction of static Process objects.
 * @throws std::bad_alloc If reaper allocation fails.
 * @throws std::system_error If the worker cannot be started.
 */
ProcessReaper& Reaper() {
    static auto* const worker = new ProcessReaper;
    return *worker;
}

/**
 * @brief Release the optional readiness descriptor independently of reaping.
 * @param state Child owner holding the readiness descriptor.
 */
void CloseReadinessHandle(ProcessState& state) noexcept {
    if (state.readiness_fd_ >= 0) {
        close(std::exchange(state.readiness_fd_, -1));
    }
}

/**
 * @brief Check whether a blocking wait can continue within the requested deadline.
 * @param state Child with an optional native readiness descriptor.
 * @param deadline Latest time at which this method may wait.
 * @return Empty error to recheck waitpid, timed_out, or a native poll error.
 */
std::error_code PauseForExit(const ProcessState& state, Deadline deadline) noexcept {
    using Milliseconds   = std::chrono::milliseconds;
    const auto remaining = deadline.Remaining();
    if (remaining == Deadline::Duration::zero()) {
        return std::make_error_code(std::errc::timed_out);
    }
    if (state.readiness_fd_ < 0) {
        constexpr auto kPollInterval =
            std::chrono::duration_cast<Deadline::Duration>(Milliseconds(10));
        std::this_thread::sleep_for(std::min(remaining, kPollInterval));
        return {};
    }

    constexpr auto kMaximumTimeout = Milliseconds(std::numeric_limits<int>::max());
    const auto     timeout =
        remaining >= kMaximumTimeout ? kMaximumTimeout : std::chrono::ceil<Milliseconds>(remaining);
    pollfd readiness{state.readiness_fd_, POLLIN, 0};
    if (poll(&readiness, 1, static_cast<int>(timeout.count())) < 0 && errno != EINTR) {
        return {errno, std::generic_category()};
    }
    if ((readiness.revents & POLLNVAL) != 0) {
        return std::make_error_code(std::errc::bad_file_descriptor);
    }
    if ((readiness.revents & POLLERR) != 0) {
        return std::make_error_code(std::errc::io_error);
    }
    return {};
}

/**
 * @brief Translate an observed terminal POSIX wait status.
 * @param status Status returned by waitpid for an exited or signaled child.
 * @return Normal exit code or terminating signal.
 */
Process::ExitStatus DecodeStatus(int status) noexcept {
    if (WIFEXITED(status)) {
        return {Process::ExitKind::EXITED, static_cast<std::uint32_t>(WEXITSTATUS(status))};
    }
    return {Process::ExitKind::SIGNALED, static_cast<std::uint32_t>(WTERMSIG(status))};
}

}  // namespace

/**
 * @brief Check whether the platform supports the generic child-launch contract.
 * @return Success or operation_not_supported.
 */
std::error_code CheckProcessLaunch() noexcept {
    return {};
}

/**
 * @brief Build a single argv string buffer and start the child under the current environment.
 * @param state Preallocated destination for the child PID and readiness descriptor.
 * @param executable Absolute executable path.
 * @param arguments Validated UTF-8 arguments.
 * @param settings Optional working directory, environment and child endpoints.
 * @return Empty error on successful launch or a native or input-size error.
 * @throws std::bad_alloc If argument or reaper storage cannot be allocated.
 */
std::error_code LaunchNative(
    ProcessState&                     state,
    const std::filesystem::path&      executable,
    std::span<const std::string_view> arguments,
    const ProcessLaunchSettings*      settings) {
    struct sigaction disposition{};
    if (sigaction(SIGCHLD, nullptr, &disposition) != 0) {
        return {errno, std::generic_category()};
    }
    if (disposition.sa_handler == SIG_IGN || (disposition.sa_flags & SA_NOCLDWAIT) != 0) {
        // Automatic reaping prevents retaining trustworthy PID ownership and exit status.
        return std::make_error_code(std::errc::operation_not_supported);
    }

    const std::array shellArguments{
        std::string_view("-c"),
        settings ? settings->shell_command_.value_or(std::string_view{}) : std::string_view{}};
    if (settings && settings->shell_command_) {
        arguments = shellArguments;
    }
    std::string bytes;
    const auto& program = executable.native();
    if (program.size() >= bytes.max_size()) {
        return std::make_error_code(std::errc::argument_list_too_long);
    }
    auto size = program.size() + 1;
    for (auto text : arguments) {
        if (text.size() >= bytes.max_size() - size) {
            return std::make_error_code(std::errc::argument_list_too_long);
        }
        size += text.size() + 1;
    }

    std::vector<char*> argv;
    if (arguments.size() > argv.max_size() - 2) {
        return std::make_error_code(std::errc::argument_list_too_long);
    }
    argv.reserve(arguments.size() + 2);
    bytes.resize(size);
    char*      next   = bytes.data();
    const auto append = [&](std::string_view text) {
        // The buffer's size and allocation remain fixed while building argv.
        argv.push_back(next);
        if (!text.empty()) {
            next = std::copy(text.begin(), text.end(), next);
        }
        *next++ = '\0';
    };
    append(program);
    for (const auto argument : arguments) {
        append(argument);
    }
    argv.push_back(nullptr);

    try {
        static_cast<void>(Reaper());
    } catch (const std::system_error& error) {
        return error.code();
    }

    char*                    emptyEnvironment[]{nullptr};
    auto*                    environment = GetNativeProcessEnvironment();
    std::vector<std::string> entries;
    std::vector<char*>       environmentPointers;
    if (settings && settings->environment_) {
        entries.reserve(settings->environment_->size());
        for (const auto& [key, value] : *settings->environment_) {
            entries.push_back(key + "=" + value);
        }
        environmentPointers.reserve(entries.size() + 1);
        for (auto& entry : entries) {
            environmentPointers.push_back(entry.data());
        }
        environmentPointers.push_back(nullptr);
        environment = environmentPointers.data();
    }
    pid_t                                      child = -1;
    std::optional<std::lock_guard<std::mutex>> launchLock;
    if constexpr (!kAtomicProcessPipe) {
        launchLock.emplace(ProcessLaunchMutex());
    }
    const auto error = SpawnNativeChild(
        child,
        program.c_str(),
        argv.data(),
        environment ? environment : emptyEnvironment,
        settings);
    if (error != 0 && child > 0) {
        // A setup failure after fork still leaves an owned child to reap.
        state.id_         = static_cast<Process::Id>(child);
        state.needs_reap_ = true;
    }
    if (error == ENOSYS) {
        return std::make_error_code(std::errc::operation_not_supported);
    }
    if (error != 0) {
        return {error, std::generic_category()};
    }

    if (child <= 0) {
        return std::make_error_code(std::errc::io_error);
    }
    state.id_           = static_cast<Process::Id>(child);
    state.needs_reap_   = true;
    state.readiness_fd_ = OpenProcessReadiness(child);
    return {};
}

/**
 * @brief Reap the exact child with a bounded or indefinite native wait.
 * @param state Exclusively owned child state.
 * @param deadline Optional deadline, or none to block in waitpid.
 * @return Final status or the first typed error.
 */
ProcessExitResult WaitNative(ProcessState& state, std::optional<Deadline> deadline) noexcept {
    const auto child = static_cast<pid_t>(state.id_);
    for (;;) {
        int        status = 0;
        const auto waited = waitpid(child, &status, deadline ? WNOHANG : 0);
        if (waited == child && (WIFEXITED(status) || WIFSIGNALED(status))) {
            state.needs_reap_ = false;
            CloseReadinessHandle(state);
            return ProcessExitResult::Success(DecodeStatus(status));
        }
        if (waited < 0 && errno != EINTR) {
            const auto error = std::error_code(errno, std::generic_category());
            if (error == std::errc::no_child_process) {
                state.needs_reap_ = false;
                state.wait_error_ = error;
                CloseReadinessHandle(state);
            }
            return ProcessExitResult::Failure(error);
        }
        if (deadline) {
            if (const auto error = PauseForExit(state, *deadline)) {
                return ProcessExitResult::Failure(error);
            }
        }
    }
}

/**
 * @brief Collect an already exited child or transfer the remaining wait to the shared reaper.
 * @param state Owned child state.
 */
void DetachNative(std::unique_ptr<ProcessState> state) noexcept {
    CloseReadinessHandle(*state);
    if (state->needs_reap_) {
        // A paused or interrupted child remains eligible for later reaping.
        const auto child  = static_cast<pid_t>(state->id_);
        int        status = 0;
        const auto result = waitpid(child, &status, WNOHANG);
        if ((result == child && (WIFEXITED(status) || WIFSIGNALED(status))) ||
            (result < 0 && errno == ECHILD)) {
            return;
        }
        Reaper().Adopt(std::move(state));
    }
}

/**
 * @brief Read the process identifier from the POSIX runtime.
 * @return Current native process identifier.
 */
Process::Id CurrentNativeProcessId() noexcept {
    return static_cast<Process::Id>(getpid());
}

}  // namespace XOS::Common::Detail
