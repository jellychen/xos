/**
 * @file pipe.cc
 * @brief Creates POSIX pipe endpoints and performs SIGPIPE-safe nonblocking transfers.
 */

#include "pipe-descriptors.h"
#include "../../process-pipe.h"

#include <algorithm>
#include <cerrno>
#include <limits>

#include <fcntl.h>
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
    return ProcessTransfer::Failure({error, std::generic_category()});
}

}  // namespace

/**
 * @brief Create close-on-exec pipe descriptors that cannot alias child standard streams.
 * @param output Result descriptor pair.
 * @return Zero or the native setup failure.
 */
int CreateProcessPipeDescriptors(int (&output)[2]) noexcept {
#if defined(__linux__) || defined(__FreeBSD__) || defined(__OpenBSD__) || defined(__NetBSD__) || defined(__DragonFly__)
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
            const auto relocated = fcntl(fd, F_DUPFD_CLOEXEC, 3);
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
    int descriptors[2];
    if (const int error = CreateProcessPipeDescriptors(descriptors)) {
        return ProcessPipePair::Failure({error, std::generic_category()});
    }
    const auto parent = parentReads ? descriptors[0] : descriptors[1];
    if (fcntl(parent, F_SETFL, O_NONBLOCK) < 0) {
        return ProcessPipePair::Failure({CloseFailedPipe(descriptors), std::generic_category()});
    }
    return ProcessPipePair::Success({parent, parentReads ? descriptors[1] : descriptors[0]});
}

/**
 * @brief Open the null device as a close-on-exec child endpoint.
 * @param forReading True for child input.
 * @return Owned descriptor or the native error.
 */
Result<ProcessHandle, std::error_code> OpenProcessNull(bool forReading) {
    using OpenResult = Result<ProcessHandle, std::error_code>;
    int fd = open("/dev/null", (forReading ? O_RDONLY : O_WRONLY) | O_CLOEXEC);
    if (fd >= 0 && fd < 3) {
        const auto moved = fcntl(fd, F_DUPFD_CLOEXEC, 3);
        const int error = errno;
        close(fd);
        if (moved < 0) {
            return OpenResult::Failure({error, std::generic_category()});
        }
        fd = moved;
    }
    return fd < 0 ? OpenResult::Failure({errno, std::generic_category()}) : OpenResult::Success(fd);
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
        readCount = read(static_cast<int>(handle), output.data(),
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
    sigset_t blocked;
    sigset_t original;
    sigemptyset(&blocked);
    sigaddset(&blocked, SIGPIPE);
    if (const int error = pthread_sigmask(SIG_BLOCK, &blocked, &original)) {
        return TransferError(error);
    }
    sigset_t pending;
    const bool canInspect = sigpending(&pending) == 0;
    const bool alreadyPending = !canInspect || sigismember(&pending, SIGPIPE) == 1;
    ssize_t written;
    do {
        written = write(static_cast<int>(handle), input.data(),
                        std::min(input.size(), static_cast<std::size_t>(std::numeric_limits<ssize_t>::max())));
    } while (written < 0 && errno == EINTR);
    const int error = written < 0 ? errno : 0;
    if (error == EPIPE && !alreadyPending && sigpending(&pending) == 0 &&
        sigismember(&pending, SIGPIPE) == 1) {
        int signal = 0;
        static_cast<void>(sigwait(&blocked, &signal));
    }
    pthread_sigmask(SIG_SETMASK, &original, nullptr);
    return written < 0 ? TransferError(error) : ProcessTransfer::Success(written);
}

}  // namespace XOS::Common::Detail
