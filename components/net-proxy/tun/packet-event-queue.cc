/**
 * @file packet-event-queue.cc
 * @brief Integrates POSIX descriptors and Windows signal handles with native queues.
 */

#include "packet-event-queue.h"

#include <algorithm>
#include <cerrno>
#include <climits>
#include <utility>

#if defined(_WIN32)
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0602
#endif
#include <windows.h>
#elif (defined(__linux__) || defined(__OHOS__)) && __has_include(<sys/epoll.h>)
#define XOS_NET_PROXY_EPOLL
#include <sys/epoll.h>
#include <unistd.h>
#elif (                                                                                          \
    defined(__APPLE__) || defined(__FreeBSD__) || defined(__NetBSD__) || defined(__OpenBSD__) || \
    defined(__DragonFly__)) &&                                                                   \
    __has_include(<sys/event.h>)
#define XOS_NET_PROXY_KQUEUE
#include <fcntl.h>
#include <sys/event.h>
#include <unistd.h>
#endif

namespace XOS::NetProxy::Detail {

/**
 * @brief Native queue state and currently installed interest.
 */
struct PacketEventQueueState {
    /**
     * @brief Borrowed native descriptor or event from the packet owner.
     */
    std::intptr_t source_ = -1;

#if defined(_WIN32)
    // The system wait posts the Wintun signal into the completion queue.
    HANDLE   port_  = nullptr;
    PTP_WAIT wait_  = nullptr;
    bool     armed_ = false;
#elif defined(XOS_NET_PROXY_EPOLL) || defined(XOS_NET_PROXY_KQUEUE)
    // epoll keeps one registration. kqueue uses one-shot filters for each direction.
    int      queue_ = -1;
    unsigned mask_  = 0;
#endif

    /**
     * @brief Release platform resources after all native notifications are quiescent.
     */
    ~PacketEventQueueState();
};

namespace {

#if defined(_WIN32)
/**
 * @brief Forward a system-managed wait notification to the completion port.
 * @param context Borrowed queue retained until all wait callbacks finish.
 */
void CALLBACK PostReadiness(PTP_CALLBACK_INSTANCE, void* context, PTP_WAIT, TP_WAIT_RESULT) {
    const auto& state = *static_cast<const PacketEventQueueState*>(context);
    static_cast<void>(PostQueuedCompletionStatus(state.port_, 0, 1, nullptr));
}
#endif

#if defined(_WIN32) || defined(XOS_NET_PROXY_EPOLL)
/**
 * @brief Round a positive timeout up to the native millisecond resolution.
 * @param deadline Time to stop waiting.
 * @return Bounded native timeout, zero for an expired deadline.
 */
int Milliseconds(Common::Deadline deadline) noexcept {
    using namespace std::chrono;
    const auto duration = std::min(
        deadline.Remaining(), duration_cast<Common::Deadline::Duration>(milliseconds(INT_MAX)));
    return static_cast<int>(ceil<milliseconds>(duration).count());
}
#endif

}  // namespace

/**
 * @brief Close the native event queue and its registration.
 */
PacketEventQueueState::~PacketEventQueueState() {
#if defined(_WIN32)
    if (wait_) {
        SetThreadpoolWait(wait_, nullptr, nullptr);
        WaitForThreadpoolWaitCallbacks(wait_, TRUE);
        CloseThreadpoolWait(wait_);
    }
    if (port_) {
        CloseHandle(port_);
    }
#elif defined(XOS_NET_PROXY_EPOLL) || defined(XOS_NET_PROXY_KQUEUE)
    if (queue_ >= 0) {
        static_cast<void>(close(queue_));
    }
#endif
}

/**
 * @brief Allocate the native queue and retain the source identity.
 * @param source Borrowed platform descriptor or event.
 * @return Owned queue or the reason it could not be created.
 */
Result<std::unique_ptr<PacketEventQueue>> PacketEventQueue::Open(std::intptr_t source) {
    using QueueResult = Result<std::unique_ptr<PacketEventQueue>>;
    auto state        = std::make_unique<PacketEventQueueState>();
    state->source_    = source;
#if defined(_WIN32)
    state->port_ = CreateIoCompletionPort(INVALID_HANDLE_VALUE, nullptr, 0, 1);
    if (state->port_) {
        state->wait_ = CreateThreadpoolWait(PostReadiness, state.get(), nullptr);
    }
    if (!state->wait_) {
        return QueueResult::Failure(
            std::error_code(static_cast<int>(GetLastError()), std::system_category()));
    }
#elif defined(XOS_NET_PROXY_EPOLL)
    state->queue_ = epoll_create1(EPOLL_CLOEXEC);
    if (state->queue_ == -1) {
        return QueueResult::Failure(std::error_code(errno, std::generic_category()));
    }
#elif defined(XOS_NET_PROXY_KQUEUE)
    state->queue_ = kqueue();
    if (state->queue_ == -1 || fcntl(state->queue_, F_SETFD, FD_CLOEXEC) == -1) {
        return QueueResult::Failure(std::error_code(errno, std::generic_category()));
    }
#else
    return QueueResult::Failure(std::make_error_code(std::errc::operation_not_supported));
#endif
    return QueueResult::Success(
        std::unique_ptr<PacketEventQueue>(new PacketEventQueue(std::move(state))));
}

/**
 * @brief Retain initialized platform resources.
 * @param state Owned native queue state.
 */
PacketEventQueue::PacketEventQueue(std::unique_ptr<PacketEventQueueState>&& state) noexcept
    : state_(std::move(state)) {
}

/**
 * @brief Release native registrations before the borrowed device closes.
 */
PacketEventQueue::~PacketEventQueue() = default;

/**
 * @brief Arm interested directions and wait on the platform queue.
 * @param read Whether a receive operation is pending.
 * @param write Whether a send operation is pending.
 * @param deadline Latest time to wait.
 * @return Native queue failure, or an empty code on readiness or timeout.
 */
std::error_code PacketEventQueue::Wait(bool read, bool write, Common::Deadline deadline) noexcept {
    auto& state = *state_;
#if defined(_WIN32)
    static_cast<void>(write);
    if (read && !state.armed_) {
        state.armed_ = true;
        SetThreadpoolWait(state.wait_, reinterpret_cast<HANDLE>(state.source_), nullptr);
    }
    DWORD       bytes     = 0;
    ULONG_PTR   key       = 0;
    OVERLAPPED* operation = nullptr;
    if (GetQueuedCompletionStatus(state.port_, &bytes, &key, &operation, Milliseconds(deadline))) {
        state.armed_ = false;
        return {};
    }
    const auto error = GetLastError();
    return error == WAIT_TIMEOUT ? std::error_code{}
                                 : std::error_code(static_cast<int>(error), std::system_category());
#elif defined(XOS_NET_PROXY_EPOLL)
    const unsigned mask = (read ? EPOLLIN : 0U) | (write ? EPOLLOUT : 0U);
    if (mask != state.mask_) {
        epoll_event event{};
        event.events = mask;
        if (epoll_ctl(
                state.queue_,
                state.mask_ == 0 ? EPOLL_CTL_ADD : EPOLL_CTL_MOD,
                static_cast<int>(state.source_),
                &event) == -1) {
            return {errno, std::generic_category()};
        }
        state.mask_ = mask;
    }
    epoll_event event{};
    const int   count = epoll_wait(state.queue_, &event, 1, Milliseconds(deadline));
    return count == -1 && errno != EINTR ? std::error_code(errno, std::generic_category())
                                         : std::error_code{};
#elif defined(XOS_NET_PROXY_KQUEUE)
    using Kevent = struct kevent;
    Kevent interests[2]{};
    int    updates = 0;
    if (read) {
        EV_SET(&interests[updates], state.source_, EVFILT_READ, EV_ADD | EV_ONESHOT, 0, 0, 0);
        ++updates;
    }
    if (write) {
        EV_SET(&interests[updates], state.source_, EVFILT_WRITE, EV_ADD | EV_ONESHOT, 0, 0, 0);
        ++updates;
    }
    using namespace std::chrono;
    const auto     remaining = duration_cast<nanoseconds>(std::min(
        deadline.Remaining(), duration_cast<Common::Deadline::Duration>(seconds(INT_MAX))));
    const auto     whole     = duration_cast<seconds>(remaining);
    const timespec timeout{
        static_cast<time_t>(whole.count()), static_cast<long>((remaining - whole).count())};
    Kevent    events[2]{};
    const int count = kevent(state.queue_, interests, updates, events, 2, &timeout);
    if (count == -1 && errno != EINTR) {
        return {errno, std::generic_category()};
    }
    for (int index = 0; index < count; ++index) {
        if ((events[index].flags & EV_ERROR) != 0 && events[index].data != 0) {
            return {static_cast<int>(events[index].data), std::generic_category()};
        }
    }
    return {};
#else
    static_cast<void>(state);
    static_cast<void>(read);
    static_cast<void>(write);
    static_cast<void>(deadline);
    return std::make_error_code(std::errc::operation_not_supported);
#endif
}

}  // namespace XOS::NetProxy::Detail
