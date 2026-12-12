/**
 * @file pipe.cc
 * @brief Creates POSIX pipe endpoints and performs SIGPIPE-safe nonblocking transfers.
 */

#include "pipe-descriptors.h"
#include "../../process-pipe.h"
#include "../../../files/posix-descriptor.h"

#include <algorithm>
#include <cerrno>
#include <limits>

#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <unistd.h>

namespace XOS::Common::Detail {
namespace {

/**
 * @brief Preserve the current error when closing descriptors during rollback.
 * @param descriptors Pipe descriptors already opened by the caller.
 * @return The error captured before cleanup.
 */
int CloseFailedPipe(const int (&descriptors)[2]) noexcept {
    const int error = errno;
    close(descriptors[0]);
    close(descriptors[1]);
    return error;
}

/**
 * @brief Convert a native descriptor error to the portable transfer result.
 * @param error Native errno.
 * @return Failed transfer with the original errno.
 */
ProcessTransfer TransferError(int error) noexcept {
    if (error == EAGAIN || error == EWOULDBLOCK) {
        return ProcessTransfer::Failure(
            std::make_error_code(std::errc::resource_unavailable_try_again));
    }
    return ProcessTransfer::Failure({error, std::generic_category()});
}

}  // namespace

/**
 * @brief Share launch exclusion during fallback close-on-exec setup.
 * @return Mutex used by Common-managed subprocesses.
 */
std::mutex& ProcessLaunchMutex() noexcept {
    static std::mutex mutex;
    return mutex;
}

/**
 * @brief Create close-on-exec pipe descriptors that cannot alias child standard streams.
 * @param output Result descriptor pair.
 * @return Zero or the native setup failure.
 */
int CreateProcessPipeDescriptors(int (&output)[2]) noexcept {
#if defined(__linux__) || defined(__FreeBSD__) || defined(__OpenBSD__) || defined(__NetBSD__) || \
    defined(__DragonFly__)
    if (pipe2(output, O_CLOEXEC) != 0) {
        return errno;
    }
#else
    if (pipe(output) != 0) {
        return errno;
    }
    if (fcntl(output[0], F_SETFD, FD_CLOEXEC) < 0 || fcntl(output[1], F_SETFD, FD_CLOEXEC) < 0) {
        return CloseFailedPipe(output);
    }
#endif
    for (auto& fd : output) {
        if (fd < 3) {
            const auto relocated = DuplicateCloseOnExec(fd, 3);
            if (relocated < 0) {
                return CloseFailedPipe(output);
            }
            close(fd);
            fd = relocated;
        }
    }
    return 0;
}

/**
 * @brief Select the parent endpoint and make only that side nonblocking.
 * @param parentReads True to place the read side in the parent.
 * @return Owned endpoint pair or the native error.
 */
ProcessPipePair OpenProcessPipe(bool parentReads) {
    std::optional<std::lock_guard<std::mutex>> launchLock;
    if constexpr (!kAtomicProcessPipe) {
        launchLock.emplace(ProcessLaunchMutex());
    }
    int descriptors[2];
    if (const int error = CreateProcessPipeDescriptors(descriptors)) {
        return ProcessPipePair::Failure({error, std::generic_category()});
    }
    const auto parent = parentReads ? descriptors[0] : descriptors[1];
    if (fcntl(parent, F_SETFL, O_NONBLOCK) < 0) {
        return ProcessPipePair::Failure({CloseFailedPipe(descriptors), std::generic_category()});
    }
#ifdef F_SETNOSIGPIPE
    // Darwin can deliver a pipe SIGPIPE to the process even when this thread masks it.
    if (!parentReads && fcntl(parent, F_SETNOSIGPIPE, 1) < 0) {
        return ProcessPipePair::Failure({CloseFailedPipe(descriptors), std::generic_category()});
    }
#endif
    return ProcessPipePair::Success({parent, parentReads ? descriptors[1] : descriptors[0]});
}

/**
 * @brief Open the null device as a close-on-exec child endpoint.
 * @param forReading True for child input.
 * @return Owned descriptor or the native error.
 */
Result<ProcessHandle, std::error_code> OpenProcessNull(bool forReading) {
    using OpenResult = Result<ProcessHandle, std::error_code>;
#ifdef O_CLOEXEC
    int fd = open("/dev/null", (forReading ? O_RDONLY : O_WRONLY) | O_CLOEXEC);
    if (fd >= 0 && fd < 3) {
        const auto moved = DuplicateCloseOnExec(fd, 3);
        const int  error = errno;
        close(fd);
        if (moved < 0) {
            return OpenResult::Failure({error, std::generic_category()});
        }
        fd = moved;
    }
    return fd < 0 ? OpenResult::Failure({errno, std::generic_category()}) : OpenResult::Success(fd);
#else
    static_cast<void>(forReading);
    return OpenResult::Failure(std::make_error_code(std::errc::operation_not_supported));
#endif
}

/**
 * @brief Duplicate a borrowed descriptor into the child setup's private range.
 * @param handle Borrowed source descriptor.
 * @return Owned close-on-exec descriptor or a native error.
 */
Result<ProcessHandle, std::error_code> DuplicateProcessStream(ProcessHandle handle) {
    using Duplicated = Result<ProcessHandle, std::error_code>;
    if (handle < 0 || handle > std::numeric_limits<int>::max()) {
        return Duplicated::Failure(std::make_error_code(std::errc::bad_file_descriptor));
    }
    const auto copy = DuplicateCloseOnExec(static_cast<int>(handle), 3);
    return copy < 0 ? Duplicated::Failure({errno, std::generic_category()})
                    : Duplicated::Success(copy);
}

/**
 * @brief Close a valid descriptor owned by the parent.
 * @param handle Descriptor or the closed sentinel.
 */
void CloseProcessStream(ProcessHandle handle) noexcept {
    if (handle != kInheritProcessStream) {
        close(static_cast<int>(handle));
    }
}

/**
 * @brief Read from a nonblocking POSIX pipe, retrying interruptions.
 * @param handle Parent reading endpoint.
 * @param output Destination bytes.
 * @return Bytes read, EOF, or the underlying I/O error.
 */
ProcessTransfer ReadProcessStream(ProcessHandle handle, std::span<char> output) noexcept {
    ssize_t readCount;
    do {
        readCount = read(
            static_cast<int>(handle),
            output.data(),
            std::min(output.size(), static_cast<std::size_t>(std::numeric_limits<ssize_t>::max())));
    } while (readCount < 0 && errno == EINTR);
    return readCount < 0 ? TransferError(errno) : ProcessTransfer::Success(readCount);
}

/**
 * @brief Write available bytes without letting a closed child pipe deliver SIGPIPE to the caller.
 * @param handle Parent writing endpoint.
 * @param input Borrowed data.
 * @return Bytes written, or a typed I/O error.
 */
ProcessTransfer WriteProcessStream(ProcessHandle handle, std::string_view input) noexcept {
    const auto writeBytes = [&]() noexcept {
        ssize_t written;
        do {
            written = write(
                static_cast<int>(handle),
                input.data(),
                std::min(
                    input.size(), static_cast<std::size_t>(std::numeric_limits<ssize_t>::max())));
        } while (written < 0 && errno == EINTR);
        return written < 0 ? TransferError(errno) : ProcessTransfer::Success(written);
    };
#ifdef F_SETNOSIGPIPE
    return writeBytes();
#else
    sigset_t blocked;
    sigset_t original;
    sigemptyset(&blocked);
    sigaddset(&blocked, SIGPIPE);
    if (const int error = pthread_sigmask(SIG_BLOCK, &blocked, &original)) {
        return TransferError(error);
    }
    sigset_t pending;
    if (sigpending(&pending) != 0) {
        const int error = errno;
        pthread_sigmask(SIG_SETMASK, &original, nullptr);
        return TransferError(error);
    }
    const bool alreadyPending = sigismember(&pending, SIGPIPE) == 1;
    auto       result         = writeBytes();
    if (!result && result.GetError() == std::errc::broken_pipe && !alreadyPending &&
        sigpending(&pending) == 0 && sigismember(&pending, SIGPIPE) == 1) {
        int signal = 0;
        static_cast<void>(sigwait(&blocked, &signal));
    }
    pthread_sigmask(SIG_SETMASK, &original, nullptr);
    return result;
#endif
}

/**
 * @brief Wait until an open pipe can transfer data, closes, or reaches the timeout.
 * @param endpoints Parent descriptors in stdin, stdout and stderr order.
 * @param deadline Optional limit for the native poll.
 * @return Empty status for a readiness change or an interrupted wait, or a native error.
 */
std::error_code WaitForProcessStreams(
    const std::array<ProcessHandle, 3>& endpoints,
    std::optional<Deadline>             deadline) noexcept {
    std::array<pollfd, 3> descriptors{
        {
         {static_cast<int>(endpoints[0]), POLLOUT, 0},
         {static_cast<int>(endpoints[1]), POLLIN, 0},
         {static_cast<int>(endpoints[2]), POLLIN, 0},
         }
    };
    int timeout = -1;
    if (deadline) {
        using Milliseconds       = std::chrono::milliseconds;
        constexpr auto kMaximum  = Milliseconds(std::numeric_limits<int>::max());
        const auto     remaining = deadline->Remaining();
        timeout                  = static_cast<int>(
            (remaining >= kMaximum ? kMaximum : std::chrono::ceil<Milliseconds>(remaining))
                .count());
    }
    if (poll(descriptors.data(), descriptors.size(), timeout) < 0 && errno != EINTR) {
        return {errno, std::generic_category()};
    }
    return {};
}

}  // namespace XOS::Common::Detail
