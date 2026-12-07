/**
 * @file io-poller-kqueue.cc
 * @brief Collects descriptor readiness and cross-thread wake events on Apple kqueue.
 */

#include "io-poller.h"

#if defined(__APPLE__)

#include "../../../diagnostics/check.h"

#include <array>
#include <cerrno>

#include <fcntl.h>
#include <sys/event.h>
#include <unistd.h>

namespace XOS::Common::Detail {
namespace {

/**
 * @brief Identifies the user-triggered wake filter separately from watched descriptors.
 */
constexpr std::uint64_t kWakeIdent = 0;

/**
 * @brief Change one kqueue filter, retrying interrupted control operations.
 * @param queue Event queue descriptor.
 * @param change Filter to add, remove or trigger.
 * @return Zero on success or a positive errno value.
 */
int ChangeFilter(int queue, const kevent64_s& change) noexcept {
    int result;
    do {
        result = kevent64(queue, &change, 1, nullptr, 0, 0, nullptr);
    } while (result == -1 && errno == EINTR);
    return result == -1 ? errno : 0;
}

/**
 * @brief Build a readiness registration or deletion for an owned descriptor.
 * @param id Run loop registration identifier.
 * @param fd Borrowed descriptor.
 * @param filter Native read or write filter.
 * @param flags Filter operation.
 * @return Prepared native filter change.
 */
kevent64_s MakeFilter(std::uint64_t id, int fd, short filter, unsigned short flags) noexcept {
    kevent64_s change{};
    change.ident  = static_cast<std::uint64_t>(fd);
    change.filter = filter;
    change.flags  = flags;
    change.udata  = id;
    return change;
}

/**
 * @brief Normalize kqueue readiness while preserving EOF and pending socket errors.
 * @param event Descriptor event retrieved from the kernel.
 * @return Native poll flags representing the ready conditions.
 */
short ReadinessMask(const kevent64_s& event) noexcept {
    short mask = event.filter == EVFILT_READ ? POLLIN : POLLOUT;
    if ((event.flags & EV_EOF) != 0) {
        mask |= POLLHUP;
    }
    if ((event.flags & EV_ERROR) != 0 || ((event.flags & EV_EOF) != 0 && event.fflags != 0)) {
        mask |= POLLERR;
    }
    return mask;
}

}  // namespace

/**
 * @brief Create a kqueue and register its cross-thread user wake event.
 * @throws std::system_error If creation or wake registration fails.
 */
void IoPoller::OpenNative() {
    const int queue = kqueue();
    if (queue == -1) {
        throw std::system_error(errno, std::generic_category(), "kqueue");
    }
    kevent64_s wake{};
    wake.ident  = kWakeIdent;
    wake.filter = EVFILT_USER;
    wake.flags  = EV_ADD | EV_CLEAR;

    // Darwin kqueues are not inherited across fork. Set close-on-exec for an in-place exec too.
    const int error = fcntl(queue, F_SETFD, FD_CLOEXEC) == -1 ? errno : ChangeFilter(queue, wake);
    if (error != 0) {
        close(queue);
        throw std::system_error(error, std::generic_category(), "kqueue wake setup");
    }
    wait_fd_        = queue;
    has_native_fds_ = true;
}

/**
 * @brief Add level-triggered read and write filters.
 * @param id Watch generation returned with each readiness event.
 * @param fd Borrowed descriptor.
 * @param mask Poll interest mask.
 * @return Empty error on success, or the reason native registration failed.
 */
std::error_code IoPoller::RegisterNative(std::uint64_t id, int fd, short mask) noexcept {
    constexpr std::array<short, 2> kInterests{POLLIN, POLLOUT};
    constexpr std::array<short, 2> kFilters{EVFILT_READ, EVFILT_WRITE};

    short added = 0;
    for (std::size_t index = 0; index < kInterests.size(); ++index) {
        const short interest = kInterests[index];
        if ((mask & interest) == 0) {
            continue;
        }
        const int error = ChangeFilter(wait_fd_, MakeFilter(id, fd, kFilters[index], EV_ADD));
        if (error != 0) {
            RemoveNative(fd, added);
            // Some open descriptors reject filters but can still be observed by poll.
            if (error == EINVAL || error == ENOTSUP || error == EOPNOTSUPP || error == EBADF) {
                return std::make_error_code(std::errc::operation_not_supported);
            }
            return {error, std::generic_category()};
        }
        added |= interest;
    }
    return {};
}

/**
 * @brief Delete all installed filters before the descriptor may be reused.
 * @param fd Registered descriptor.
 * @param mask Interest mask of filters successfully installed.
 */
void IoPoller::RemoveNative(int fd, short mask) noexcept {
    if ((mask & POLLIN) != 0) {
        CHECK(ChangeFilter(wait_fd_, MakeFilter(0, fd, EVFILT_READ, EV_DELETE)) == 0);
    }
    if ((mask & POLLOUT) != 0) {
        CHECK(ChangeFilter(wait_fd_, MakeFilter(0, fd, EVFILT_WRITE, EV_DELETE)) == 0);
    }
}

/**
 * @brief Collect a bounded batch of native watch events, skipping the wake filter.
 * @param output Storage for normalized readiness.
 * @param timeoutMs Milliseconds to wait, or -1 for an indefinite wait.
 * @return Number of descriptor events placed into output.
 * @throws std::system_error If the kevent wait fails.
 */
std::size_t IoPoller::WaitNative(std::span<IoReadyEvent> output, int timeoutMs) {
    const timespec timeout{timeoutMs / 1000, (timeoutMs % 1000) * 1000000L};
    std::array<kevent64_s, native_batch_size_> events;
    const int                                  ready = kevent64(
        wait_fd_,
        nullptr,
        0,
        events.data(),
        static_cast<int>(events.size()),
        0,
        timeoutMs < 0 ? nullptr : &timeout);
    if (ready < 0 && errno != EINTR) {
        throw std::system_error(errno, std::generic_category(), "kevent64");
    }

    std::size_t count = 0;
    for (int index = 0; index < ready; ++index) {
        const auto& event = events[static_cast<std::size_t>(index)];
        if (event.filter != EVFILT_USER) {
            output[count++] = {event.udata, ReadinessMask(event)};
        }
    }
    return count;
}

/**
 * @brief Trigger the persistent user event. The kernel coalesces repeated wakeups.
 */
void IoPoller::Wake() const noexcept {
    kevent64_s wake{};
    wake.ident  = kWakeIdent;
    wake.filter = EVFILT_USER;
    wake.fflags = NOTE_TRIGGER;
    CHECK(ChangeFilter(wait_fd_, wake) == 0);
}

}  // namespace XOS::Common::Detail

#endif  // defined(__APPLE__)
