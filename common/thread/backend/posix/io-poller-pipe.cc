/**
 * @file io-poller-pipe.cc
 * @brief Provides an interruptible poll backend for other POSIX systems.
 */

#include "io-poller.h"

#if !defined(__APPLE__) && (!defined(__linux__) || defined(__OHOS__))

#include "../../../diagnostics/check.h"
#include "../../../process/backend/posix/pipe-descriptors.h"

#include <array>
#include <cerrno>

#include <fcntl.h>
#include <unistd.h>

namespace XOS::Common::Detail {

/**
 * @brief Create a nonblocking wake pipe before publishing it to producers.
 * @throws std::system_error If the pipe cannot be opened or configured.
 */
void IoPoller::OpenNative() {
    std::array<int, 2> pipeFds;
#if defined(__FreeBSD__) || defined(__NetBSD__) || defined(__OpenBSD__) || \
    defined(__DragonFly__) || defined(__OHOS__)
    // Close-on-exec must be set during creation so a concurrent spawn cannot inherit either end.
    if (pipe2(pipeFds.data(), O_CLOEXEC | O_NONBLOCK) == -1) {
        throw std::system_error(errno, std::generic_category(), "pipe2");
    }
#else
    // Serialize the non-atomic pipe setup with Common-managed child launches.
    const std::lock_guard lock(ProcessLaunchMutex());
    if (pipe(pipeFds.data()) == -1) {
        throw std::system_error(errno, std::generic_category(), "pipe");
    }
    for (const int fd : pipeFds) {
        if (fcntl(fd, F_SETFD, FD_CLOEXEC) == -1 || fcntl(fd, F_SETFL, O_NONBLOCK) == -1) {
            const int error = errno;
            close(pipeFds[0]);
            close(pipeFds[1]);
            throw std::system_error(error, std::generic_category(), "fcntl wake pipe");
        }
    }
#endif
    wait_fd_ = pipeFds[0];
    wake_fd_ = pipeFds[1];
}

/**
 * @brief Route all registrations through the portable poll list.
 * @param id Watch generation.
 * @param fd Borrowed descriptor.
 * @param mask Poll interest flags.
 * @return Always requests poll fallback.
 */
std::error_code
IoPoller::RegisterNative(std::uint64_t /*id*/, int /*fd*/, short /*mask*/) noexcept {
    return std::make_error_code(std::errc::operation_not_supported);
}

/**
 * @brief Reject a removal on a backend that has no native registrations.
 * @param fd Descriptor that would be registered by the native backend.
 * @param mask Interest flags that would be passed to the native backend.
 */
void IoPoller::RemoveNative(int /*fd*/, short /*mask*/) noexcept {
    CHECK(false);
}

/**
 * @brief Drain at most one chunk of wake bytes.
 * @param output Unused native output storage.
 * @param timeoutMs Must be zero because poll already observed wake readiness.
 * @return Zero because all descriptors use the poll list.
 */
std::size_t IoPoller::WaitNative(std::span<IoReadyEvent> /*output*/, int timeoutMs) {
    CHECK(timeoutMs == 0);
    std::array<char, 256> pendingBytes;
    const auto            bytes = read(wait_fd_, pendingBytes.data(), pendingBytes.size());
    CHECK(bytes > 0 || (bytes == -1 && (errno == EINTR || errno == EAGAIN)));
    return 0;
}

/**
 * @brief Write a nonblocking wake byte. A full pipe already wakes poll.
 */
void IoPoller::Wake() const noexcept {
    constexpr char kWakeByte = 0;
    ssize_t        written;
    do {
        written = write(wake_fd_, &kWakeByte, sizeof(kWakeByte));
    } while (written == -1 && errno == EINTR);
    CHECK(written == 1 || (written == -1 && errno == EAGAIN));
}

}  // namespace XOS::Common::Detail

#endif  // !defined(__APPLE__) && (!defined(__linux__) || defined(__OHOS__))
