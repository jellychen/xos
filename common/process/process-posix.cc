/**
 * @file process-posix.cc
 * @brief Starts native POSIX children and reaps them without transferring unrelated child status.
 */

#include "process.h"
#include "process-state.h"

#if !defined(_WIN32)

#if defined(__unix__) || defined(__APPLE__)
#include <unistd.h>
#endif

#if defined(__APPLE__)
#include <TargetConditionals.h>
#endif

#if defined(__linux__) || defined(__FreeBSD__) || defined(__OpenBSD__) || defined(__NetBSD__) || \
    defined(__DragonFly__) || (defined(__APPLE__) && TARGET_OS_OSX)
#define COMMON_USE_POSIX_PROCESS
#endif

#ifdef COMMON_USE_POSIX_PROCESS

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

#ifdef __ANDROID__
#include <fcntl.h>
#else
#include <spawn.h>
#endif

#ifdef __linux__
#include <sys/syscall.h>
#endif

extern char** environ;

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

    // Changes to the intrusive list are protected by the mutex and wake the only reaper.
    std::mutex                    mutex_;
    std::condition_variable       changed_;
    std::unique_ptr<ProcessState> children_;
    std::thread                   worker_;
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

#ifdef __ANDROID__

/**
 * @brief Report execve errors through an atomic pipe message before returning child ownership.
 * @param child Receives the child PID when fork succeeds, even if execve fails.
 * @param program Validated absolute executable path.
 * @param argv Null-terminated array of prepared arguments.
 * @param environment Null-terminated environment.
 * @return Zero on success or a native error number.
 */
int SpawnWithExecStatus(
    pid_t&      child,
    const char* program,
    char* const argv[],
    char* const environment[]) noexcept {
    int errorPipe[2];
    if (pipe2(errorPipe, O_CLOEXEC) < 0) {
        return errno;
    }

    child = fork();
    if (child == 0) {
        // Other threads may hold runtime locks. The child uses only async-signal-safe calls.
        close(errorPipe[0]);
        execve(program, argv, environment);
        const int error = errno;
        while (write(errorPipe[1], &error, sizeof(error)) < 0 && errno == EINTR) {
        }
        _exit(127);
    }

    const int forkError = child < 0 ? errno : 0;
    close(errorPipe[1]);
    if (forkError != 0) {
        close(errorPipe[0]);
        return forkError;
    }

    // A successful exec closes the writer. A failed exec writes errno before exiting.
    int     execError = 0;
    ssize_t bytes;
    do {
        bytes = read(errorPipe[0], &execError, sizeof(execError));
    } while (bytes < 0 && errno == EINTR);
    const int readError = bytes < 0 ? errno : 0;
    close(errorPipe[0]);
    if (bytes == 0) {
        return 0;
    }
    if (readError != 0) {
        return readError;
    }
    return bytes == static_cast<ssize_t>(sizeof(execError)) && execError != 0 ? execError : EIO;
}

#endif  // __ANDROID__

/**
 * @brief Obtain the stable kernel handle for a Linux child, when the kernel permits it.
 * @param child PID returned by native launch and still owned by the parent.
 * @return Close-on-exec descriptor, or -1 for the waitpid fallback.
 */
int OpenReadinessHandle(pid_t child) noexcept {
#if defined(__linux__) && defined(SYS_pidfd_open) && defined(SYS_pidfd_send_signal)
    return static_cast<int>(syscall(SYS_pidfd_open, child, 0));
#else
    static_cast<void>(child);
    return -1;
#endif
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
 * @return Empty error on successful launch or a native or input-size error.
 * @throws std::bad_alloc If argument or reaper storage cannot be allocated.
 */
std::error_code LaunchNative(
    ProcessState&                     state,
    const std::filesystem::path&      executable,
    std::span<const std::string_view> arguments) {
    struct sigaction disposition{};
    if (sigaction(SIGCHLD, nullptr, &disposition) != 0) {
        return {errno, std::generic_category()};
    }
    if (disposition.sa_handler == SIG_IGN || (disposition.sa_flags & SA_NOCLDWAIT) != 0) {
        // Automatic reaping prevents retaining trustworthy PID ownership and exit status.
        return std::make_error_code(std::errc::operation_not_supported);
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

    char* emptyEnvironment[]{nullptr};
    auto* environment = environ != nullptr ? environ : emptyEnvironment;
    pid_t child       = -1;
#ifdef __ANDROID__
    // Bionic posix_spawn reports a child PID even when execve fails.
    const auto error = SpawnWithExecStatus(child, program.c_str(), argv.data(), environment);
    if (error != 0 && child > 0) {
        state.id_         = static_cast<Process::Id>(child);
        state.needs_reap_ = true;
    }
#else
    const auto error =
        posix_spawn(&child, program.c_str(), nullptr, nullptr, argv.data(), environment);
#endif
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
    state.readiness_fd_ = OpenReadinessHandle(child);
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
 * @brief Request SIGKILL for the owned child.
 * @param state Child still owned by this process.
 * @return Empty status on acceptance or a native error.
 */
std::error_code TerminateNative(const ProcessState& state) noexcept {
#if defined(__linux__) && defined(SYS_pidfd_open) && defined(SYS_pidfd_send_signal)
    if (state.readiness_fd_ >= 0) {
        const auto result =
            syscall(SYS_pidfd_send_signal, state.readiness_fd_, SIGKILL, nullptr, 0);
        if (result == 0) {
            return {};
        }
        return errno == ENOSYS ? std::make_error_code(std::errc::operation_not_supported)
                               : std::error_code(errno, std::generic_category());
    }
#endif
    const auto result = kill(static_cast<pid_t>(state.id_), SIGKILL);
    return result == 0 ? std::error_code{} : std::error_code(errno, std::generic_category());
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

}  // namespace XOS::Common::Detail

#else

namespace XOS::Common::Detail {

/**
 * @brief Report that generic launch is not available on this platform.
 * @return Operation-not-supported error.
 */
std::error_code CheckProcessLaunch() noexcept {
    return std::make_error_code(std::errc::operation_not_supported);
}

/**
 * @brief Reject an unavailable child launch.
 * @param state Unused child state.
 * @param executable Unused target path.
 * @param arguments Unused child arguments.
 * @return Operation-not-supported error.
 */
std::error_code LaunchNative(
    ProcessState& /*state*/,
    const std::filesystem::path& /*executable*/,
    std::span<const std::string_view> /*arguments*/) {
    return CheckProcessLaunch();
}

/**
 * @brief Reject a native wait on platforms without a launcher.
 * @param state Unused child state.
 * @param deadline Unused wait deadline.
 * @return Operation-not-supported error.
 */
ProcessExitResult WaitNative(
    ProcessState& /*state*/,
    std::optional<Deadline> /*deadline*/) noexcept {
    return ProcessExitResult::Failure(CheckProcessLaunch());
}

/**
 * @brief Reject a native termination request on unsupported platforms.
 * @param state Unused child state.
 * @return Operation-not-supported error.
 */
std::error_code TerminateNative(const ProcessState& /*state*/) noexcept {
    return CheckProcessLaunch();
}

/**
 * @brief Release a state without native resources.
 * @param state Unused child state.
 */
void DetachNative(std::unique_ptr<ProcessState> /*state*/) noexcept {
}

}  // namespace XOS::Common::Detail

#endif  // COMMON_USE_POSIX_PROCESS

namespace XOS::Common::Detail {

/**
 * @brief Read the POSIX process identifier, including on Apple mobile hosts.
 * @return Current PID or zero on a host without a native identifier.
 */
Process::Id CurrentNativeProcessId() noexcept {
#if defined(__unix__) || defined(__APPLE__)
    return static_cast<Process::Id>(getpid());
#else
    return 0;
#endif
}

}  // namespace XOS::Common::Detail

#endif  // !defined(_WIN32)
