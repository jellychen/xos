/**
 * @file command-output.cc
 * @brief Bounds synchronous system-helper execution and output on Linux.
 */

#include "command-output.h"
#include "../../backend-internal.h"
#include "commands.h"
#include "../../../../../common/functional/scope-exit.h"

#include <poll.h>
#include <sys/wait.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <limits>
#include <string_view>
#include <thread>
#include <utility>

namespace XOS::Platform::Internal {
namespace {

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

/**
 * @brief Maximum complete response accepted from a machine-readable local helper.
 */
constexpr std::size_t kOutputLimit = 64 * 1024;

/**
 * @brief Maximum output included in an error shown to the caller.
 */
constexpr std::size_t kDiagnosticLimit = 4096;

/**
 * @brief Returns the time remaining before the helper's deadline, rounded up for poll.
 * @param deadline Deadline on the monotonic clock.
 * @return Positive remaining time in milliseconds, or zero after expiration.
 */
std::chrono::milliseconds Remaining(Clock::time_point deadline) {
    return std::max(0ms, std::chrono::ceil<std::chrono::milliseconds>(deadline - Clock::now()));
}

/**
 * @brief Builds a consistent failure for an expired system helper.
 * @return Unavailable error that identifies the timeout.
 */
Error CommandTimedOut() {
    return Unavailable("The system helper timed out");
}

/**
 * @brief Classifies an unsuccessful helper exit while retaining bounded diagnostics.
 * @param output Output collected before the helper exited unsuccessfully.
 * @return Permission or availability error with the helper diagnostic when present.
 */
Error CommandFailed(std::string_view output) {
    const bool denied = output.find("Access denied") != std::string_view::npos ||
                        output.find("authentication is required") != std::string_view::npos ||
                        output.find("authentication required") != std::string_view::npos;
    return {
        denied ? ErrorCode::PERMISSION_DENIED : ErrorCode::UNAVAILABLE,
        output.empty() ? "The system helper exited unsuccessfully"
                       : std::string(output.substr(0, kDiagnosticLimit))};
}

/**
 * @brief Owns the pipe and process until both the output and exit status have been collected.
 */
class CommandOutput final {
public:

    /**
     * @brief Takes ownership before a potentially failing read or wait.
     * @param fd Owned read end of the pipe.
     * @param child Owned process ID.
     */
    CommandOutput(int fd, pid_t child) : fd_(fd), child_(child) {
    }

    /**
     * @brief Prevents duplicating ownership of the pipe and child.
     */
    CommandOutput(const CommandOutput&) = delete;

    /**
     * @brief Prevents taking ownership of an already tracked pipe and child by copy.
     */
    CommandOutput& operator=(const CommandOutput&) = delete;

    /**
     * @brief Closes the pipe and reaps an unfinished helper on every failure path.
     */
    ~CommandOutput() {
        close(fd_);
        StopLinuxCommandStream(child_);
    }

    /**
     * @brief Reads the complete output within the shared execution deadline.
     * @param deadline Monotonic deadline for the read and subsequent process wait.
     * @return Collected output, or an error from the pipe or deadline.
     */
    Result<std::string> Read(Clock::time_point deadline) const {
        std::string output;
        pollfd      pipe{fd_, POLLIN, 0};
        char        buffer[4096];
        for (auto remaining = Remaining(deadline); remaining > 0ms;
             remaining      = Remaining(deadline)) {
            const auto delay =
                std::min<std::intmax_t>(remaining.count(), std::numeric_limits<int>::max());
            const int ready = poll(&pipe, 1, static_cast<int>(delay));
            if (ready < 0) {
                if (errno == EINTR) {
                    continue;
                }
                return FileError({errno, std::generic_category()});
            }
            if (!ready) {
                continue;
            }

            // Read on hangup as well: the pipe may still contain bytes written before exit.
            const auto count = read(fd_, buffer, sizeof(buffer));
            if (count == 0) {
                return output;
            }
            if (count < 0) {
                if (errno == EINTR || errno == EAGAIN) {
                    continue;
                }
                return FileError({errno, std::generic_category()});
            }
            if (static_cast<std::size_t>(count) > kOutputLimit - output.size()) {
                return Error{
                    ErrorCode::RESOURCE_EXHAUSTED,
                    "The system helper exceeded the 64 KiB output limit"};
            }
            output.append(buffer, static_cast<std::size_t>(count));
        }
        return CommandTimedOut();
    }

    /**
     * @brief Waits for exit within the time left after receiving the output.
     * @param deadline Shared deadline for the command.
     * @param output Output used to classify an unsuccessful exit.
     * @return Success for a normal zero exit, or a portable failure.
     */
    ActionResult Wait(Clock::time_point deadline, std::string_view output) {
        int                          childExit               = -1;
        bool                         attemptedExitDescriptor = false;
        const XOS::Common::ScopeExit closeExitDescriptor([&]() noexcept {
            if (childExit >= 0) {
                close(childExit);
            }
        });
        for (;;) {
            int        status = 0;
            const auto waited = waitpid(child_, &status, WNOHANG);
            if (waited == child_) {
                child_ = -1;
                if (WIFEXITED(status) && WEXITSTATUS(status) == 0) {
                    return std::monostate{};
                }
                return CommandFailed(output);
            }
            if (waited < 0 && errno != EINTR) {
                const auto error = errno;
                if (error == ECHILD) {
                    // The host already reaped this process. We no longer own the PID.
                    child_ = -1;
                }
                return FileError({error, std::generic_category()});
            }

            // A helper can close its output before exiting, so EOF does not end the deadline.
            const auto remaining = Remaining(deadline);
            if (remaining == 0ms) {
                return CommandTimedOut();
            }
            if (!attemptedExitDescriptor) {
                attemptedExitDescriptor = true;
#ifdef SYS_pidfd_open
                // Request a wakeup on child exit instead of polling waitpid in fixed intervals.
                childExit = static_cast<int>(syscall(SYS_pidfd_open, child_, 0));
#endif
            }
            if (childExit >= 0) {
                pollfd     exit{childExit, POLLIN, 0};
                const auto delay =
                    std::min<std::intmax_t>(remaining.count(), std::numeric_limits<int>::max());
                const int ready = poll(&exit, 1, static_cast<int>(delay));
                if (ready == 0 || (ready < 0 && errno == EINTR) ||
                    (ready > 0 && (exit.revents & (POLLIN | POLLHUP)))) {
                    continue;
                }
                close(std::exchange(childExit, -1));
            }
            // Older kernels and restricted hosts can continue using the portable wait path.
            std::this_thread::sleep_for(std::min(10ms, remaining));
        }
    }

private:

    // The descriptor remains open through collection. A negative PID means it was reaped.
    const int fd_;
    pid_t     child_;
};

}  // namespace

/**
 * @brief Keeps output collection and exit waiting under the same deadline.
 * @param fd Read end transferred by the command launcher.
 * @param child Process ID transferred by the command launcher.
 * @param timeout Execution budget for the owned helper.
 * @param retainDiagnostics Whether the output is safe to include in unsuccessful exit details.
 * @return Complete response or the first portable failure.
 */
Result<std::string> CollectLinuxCommandOutput(
    int                       fd,
    pid_t                     child,
    std::chrono::milliseconds timeout,
    bool                      retainDiagnostics) {
    CommandOutput output(fd, child);
    const auto    now      = Clock::now();
    const auto    latest   = Clock::time_point::max();
    const auto    room     = std::chrono::duration_cast<std::chrono::milliseconds>(latest - now);
    const auto    deadline = timeout > room ? latest : now + timeout;
    auto          response = output.Read(deadline);
    if (std::holds_alternative<Error>(response)) {
        return response;
    }
    auto status = output.Wait(
        deadline,
        retainDiagnostics ? std::string_view(std::get<std::string>(response)) : std::string_view{});
    if (auto* error = std::get_if<Error>(&status)) {
        return std::move(*error);
    }
    return response;
}

}  // namespace XOS::Platform::Internal
