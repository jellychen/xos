/**
 * @file io-poller-epoll.cc
 * @brief Collects Linux and Android readiness through epoll with an eventfd wake source.
 */

#include "../posix/io-poller.h"

#if defined(__linux__) && !defined(__OHOS__)

#include "../../../diagnostics/check.h"

#include <array>
#include <cerrno>

#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <unistd.h>

namespace XOS::Common::Detail {
namespace {

/**
 * @brief Identifies the internal eventfd in the epoll ready list.
 */
constexpr std::uint64_t kWakeId = 0;

/**
 * @brief Apply a change to the epoll interest list.
 * @param queue Epoll descriptor.
 * @param operation Insertion or deletion operation.
 * @param fd Borrowed target descriptor.
 * @param event Event metadata for insertion, or null for deletion.
 * @return Zero on success or a positive errno value.
 */
int ChangeInterest(int queue, int operation, int fd, epoll_event* event) noexcept {
    int result;
    do {
        result = epoll_ctl(queue, operation, fd, event);
    } while (result == -1 && errno == EINTR);
    return result == -1 ? errno : 0;
}

/**
 * @brief Translate epoll readiness to the flags shared with the POSIX fallback.
 * @param events Bitmask returned by epoll.
 * @return Native poll flags representing requested readiness and terminal conditions.
 */
short ReadinessMask(std::uint32_t events) noexcept {
    return static_cast<short>(
        ((events & (EPOLLIN | EPOLLRDHUP)) != 0 ? POLLIN : 0) |
        ((events & EPOLLOUT) != 0 ? POLLOUT : 0) |
        ((events & (EPOLLHUP | EPOLLRDHUP)) != 0 ? POLLHUP : 0) |
        ((events & EPOLLERR) != 0 ? POLLERR : 0));
}

}  // namespace

/**
 * @brief Create both epoll and eventfd handles with atomic close-on-exec.
 * @throws std::system_error If descriptor creation or registration fails.
 */
void IoPoller::OpenNative() {
    const int queue = epoll_create1(EPOLL_CLOEXEC);
    if (queue == -1) {
        throw std::system_error(errno, std::generic_category(), "epoll_create1");
    }
    const int wake = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    if (wake == -1) {
        const int error = errno;
        close(queue);
        throw std::system_error(error, std::generic_category(), "eventfd");
    }

    epoll_event event{};
    event.events    = EPOLLIN;
    event.data.u64  = kWakeId;
    const int error = ChangeInterest(queue, EPOLL_CTL_ADD, wake, &event);
    if (error != 0) {
        close(wake);
        close(queue);
        throw std::system_error(error, std::generic_category(), "epoll_ctl wake setup");
    }
    wait_fd_        = queue;
    wake_fd_        = wake;
    has_native_fds_ = true;
}

/**
 * @brief Register a level-triggered watch keyed by its generation.
 * @param id Watch generation returned with each event.
 * @param fd Borrowed descriptor.
 * @param mask Native poll interest flags.
 * @return Empty error on success or the reason for rejection.
 */
std::error_code IoPoller::RegisterNative(std::uint64_t id, int fd, short mask) noexcept {
    epoll_event event{};
    // A peer that shuts down writing produces read EOF without necessarily producing EPOLLHUP.
    event.events = ((mask & POLLIN) != 0 ? (EPOLLIN | EPOLLRDHUP) : 0U) |
                   ((mask & POLLOUT) != 0 ? EPOLLOUT : 0U);
    event.data.u64  = id;
    const int error = ChangeInterest(wait_fd_, EPOLL_CTL_ADD, fd, &event);
    if (error == EPERM) {
        // Regular files and other pollable objects can lack kernel epoll support.
        return std::make_error_code(std::errc::operation_not_supported);
    }
    return error == 0 ? std::error_code{} : std::error_code(error, std::generic_category());
}

/**
 * @brief Remove the interest before releasing the duplicate.
 * @param fd Registered descriptor.
 * @param mask Original interest flags. epoll removes all interests for the descriptor.
 */
void IoPoller::RemoveNative(int fd, [[maybe_unused]] short mask) noexcept {
    // Another duplicate can keep the open file description alive after close().
    CHECK(ChangeInterest(wait_fd_, EPOLL_CTL_DEL, fd, nullptr) == 0);
}

/**
 * @brief Retrieve a native batch and clear the coalesced wake counter.
 * @param output Storage for normalized readiness.
 * @param timeoutMs Milliseconds to wait, or -1 for an indefinite wait.
 * @return Number of descriptor events placed into output.
 * @throws std::system_error If epoll_wait fails.
 */
std::size_t IoPoller::WaitNative(std::span<IoReadyEvent> output, int timeoutMs) {
    std::array<epoll_event, native_batch_size_> events;
    const int                                   ready =
        epoll_wait(wait_fd_, events.data(), static_cast<int>(events.size()), timeoutMs);
    if (ready < 0 && errno != EINTR) {
        throw std::system_error(errno, std::generic_category(), "epoll_wait");
    }

    std::size_t count = 0;
    for (int index = 0; index < ready; ++index) {
        const auto& event = events[static_cast<std::size_t>(index)];
        if (event.data.u64 != kWakeId) {
            output[count++] = {event.data.u64, ReadinessMask(event.events)};
            continue;
        }
        // With one reader, a successful read drains every prior notification at once.
        std::uint64_t wakeCount;
        const auto    bytes = read(wake_fd_, &wakeCount, sizeof(wakeCount));
        CHECK(bytes == sizeof(wakeCount) || (bytes == -1 && (errno == EINTR || errno == EAGAIN)));
    }
    return count;
}

/**
 * @brief Add a wake notification. A saturated counter already represents a pending wakeup.
 */
void IoPoller::Wake() const noexcept {
    constexpr std::uint64_t kWake = 1;
    ssize_t                 bytes;
    do {
        bytes = write(wake_fd_, &kWake, sizeof(kWake));
    } while (bytes == -1 && errno == EINTR);
    CHECK(bytes == sizeof(kWake) || (bytes == -1 && errno == EAGAIN));
}

}  // namespace XOS::Common::Detail

#endif  // defined(__linux__) && !defined(__OHOS__)
