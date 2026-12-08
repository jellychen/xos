/**
 * @file backend/native-loop.cc
 * @brief Implements completion delivery on IOCP, epoll and kqueue.
 */

#include "native-loop.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <system_error>
#include <type_traits>

#if defined(_WIN32)
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#if defined(XOS_LINK_PROBE_EPOLL)
#include <sys/epoll.h>
#else
#include <sys/event.h>
#endif
#endif

namespace XOS::LinkProbe::Detail {
namespace {

#if defined(_WIN32)
/**
 * @brief Forward one native completion event to the reactor's completion port.
 * @param context Borrowed interest kept alive until callback deregistration finishes.
 * @param timedOut Unused because registration has no independent timeout.
 */
void CALLBACK PostCompletion(void* context, [[maybe_unused]] BOOLEAN timedOut) noexcept {
    const auto& wait = *static_cast<const IoWait*>(context);
    PostQueuedCompletionStatus(wait.port_, 0, wait.key_, nullptr);
}
#elif !defined(XOS_LINK_PROBE_EPOLL)
/**
 * @brief Translate an integer key to the SDK's kqueue user data representation.
 * @param key Opaque reactor registration key.
 * @return The same bits in the native user data type.
 */
template <typename UserData>
UserData ToUserData(std::uintptr_t key) noexcept {
    if constexpr (std::is_pointer_v<UserData>) {
        return reinterpret_cast<UserData>(key);
    } else {
        return static_cast<UserData>(key);
    }
}

/**
 * @brief Recover an opaque reactor registration key.
 * @param data User data returned by kqueue.
 * @return The original key bits.
 */
template <typename UserData>
std::uintptr_t FromUserData(UserData data) noexcept {
    if constexpr (std::is_pointer_v<UserData>) {
        return reinterpret_cast<std::uintptr_t>(data);
    } else {
        return static_cast<std::uintptr_t>(data);
    }
}
#endif

#if !defined(_WIN32)
/**
 * @brief Change one descriptor interest without allocating in the reactor.
 * @param queue Kernel readiness queue.
 * @param fd Nonblocking socket or wake descriptor.
 * @param write Select writable readiness.
 * @param key Opaque registration key carried by kernel events.
 * @param add True to register the interest, false to remove it.
 * @return Zero or the last native error.
 */
int Change(int queue, int fd, bool write, std::uintptr_t key, bool add) noexcept {
    int result;
    do {
#if defined(XOS_LINK_PROBE_EPOLL)
        epoll_event change{};
        change.events   = write ? EPOLLOUT : EPOLLIN;
        change.data.u64 = key;
        result          = epoll_ctl(queue, add ? EPOLL_CTL_ADD : EPOLL_CTL_DEL, fd, &change);
#else
        struct kevent change{};
        EV_SET(
            &change,
            fd,
            write ? EVFILT_WRITE : EVFILT_READ,
            add ? EV_ADD : EV_DELETE,
            0,
            0,
            ToUserData<decltype(change.udata)>(key));
        result = kevent(queue, &change, 1, nullptr, 0, nullptr);
#endif
    } while (result < 0 && errno == EINTR);
    return result < 0 ? errno : 0;
}
#endif

}  // namespace

/**
 * @brief Open the kernel queue and its wake mechanism.
 * @throws std::system_error If a required descriptor or registration cannot be created.
 */
NativeLoop::NativeLoop() {
#if defined(_WIN32)
    port_ = CreateIoCompletionPort(INVALID_HANDLE_VALUE, nullptr, 0, 1);
    if (!port_) {
        throw std::system_error(static_cast<int>(GetLastError()), std::system_category());
    }
#else
#if defined(XOS_LINK_PROBE_EPOLL)
    queue_.emplace(epoll_create1(EPOLL_CLOEXEC));
#else
    queue_.emplace(kqueue());
#endif
    if (queue_->Get() < 0) {
        throw std::system_error(errno, std::generic_category());
    }
    int ends[2];
    if (pipe(ends) != 0) {
        throw std::system_error(errno, std::generic_category());
    }
    read_.emplace(ends[0]);
    write_.emplace(ends[1]);
    for (const int fd : {queue_->Get(), ends[0], ends[1]}) {
        if (fcntl(fd, F_SETFD, FD_CLOEXEC) < 0) {
            throw std::system_error(errno, std::generic_category());
        }
    }
    for (const int fd : ends) {
        if (const int error = SetNonblocking(fd); error != 0) {
            throw std::system_error(error, std::generic_category());
        }
    }
    if (const int error = Change(queue_->Get(), read_->Get(), false, 0, true); error != 0) {
        throw std::system_error(error, std::generic_category());
    }
#endif
}

/**
 * @brief Close the completion port or release the owned POSIX descriptors.
 */
NativeLoop::~NativeLoop() {
#if defined(_WIN32)
    CloseHandle(port_);
#endif
}

/**
 * @brief Associate a fresh diagnostic interest with its completion key.
 * @param wait Stable interest storage owned by the reactor.
 * @return Zero on success or the native error.
 */
int NativeLoop::Arm(IoWait& wait) noexcept {
    if (++key_ == 0) {
        ++key_;
    }
    wait.key_ = key_;
#if defined(_WIN32)
    if (wait.overlapped_) {
        // ConnectEx already attached its socket and posts its own completion.
        return 0;
    }
    wait.port_ = port_;
    if (!RegisterWaitForSingleObject(
            &wait.registration_,
            wait.handle_,
            PostCompletion,
            &wait,
            INFINITE,
            WT_EXECUTEONLYONCE)) {
        wait.registration_ = nullptr;
        wait.key_          = 0;
        return static_cast<int>(GetLastError());
    }
#else
    if (const int error = Change(queue_->Get(), wait.handle_, wait.write_, wait.key_, true);
        error != 0) {
        wait.key_ = 0;
        return error;
    }
#endif
    return 0;
}

/**
 * @brief Detach a previous interest before its descriptor or frame can be destroyed.
 * @param wait Interest owned by the reactor.
 */
void NativeLoop::Disarm(IoWait& wait) noexcept {
    if (wait.key_ == 0) {
        return;
    }
#if defined(_WIN32)
    // The callback only posts to IOCP. Joining it here never waits for the underlying network I/O.
    if (wait.registration_) {
        UnregisterWaitEx(wait.registration_, INVALID_HANDLE_VALUE);
        wait.registration_ = nullptr;
    }
#else
    (void)Change(queue_->Get(), wait.handle_, wait.write_, wait.key_, false);
#endif
    wait.key_ = 0;
}

/**
 * @brief Collect completion notifications without allocating.
 * @param ready Bounded output array of reactor registration keys.
 * @param timeout Milliseconds to wait, or -1 for no deadline.
 * @param count Number of keys returned.
 * @return Zero or a native queue error.
 */
int NativeLoop::Wait(std::span<NativeCompletion> ready, int timeout, std::size_t& count) noexcept {
    count = 0;
#if defined(_WIN32)
    std::array<OVERLAPPED_ENTRY, 64> events{};
    ULONG                            returned = 0;
    if (!GetQueuedCompletionStatusEx(
            port_,
            events.data(),
            static_cast<ULONG>(std::min(events.size(), ready.size())),
            &returned,
            timeout < 0 ? INFINITE : static_cast<DWORD>(timeout),
            FALSE)) {
        const auto error = GetLastError();
        return error == WAIT_TIMEOUT ? 0 : static_cast<int>(error);
    }
    for (ULONG index = 0; index < returned; ++index) {
        ready[count++] = {events[index].lpCompletionKey, events[index].lpOverlapped};
    }
#else
#if defined(XOS_LINK_PROBE_EPOLL)
    std::array<epoll_event, 64> events{};
    const int                   returned = epoll_wait(
        queue_->Get(),
        events.data(),
        static_cast<int>(std::min(events.size(), ready.size())),
        timeout);
#else
    std::array<struct kevent, 64> events{};
    const timespec                delay{timeout / 1000, (timeout % 1000) * 1000000L};
    const int                     returned = kevent(
        queue_->Get(),
        nullptr,
        0,
        events.data(),
        static_cast<int>(std::min(events.size(), ready.size())),
        timeout < 0 ? nullptr : &delay);
#endif
    if (returned < 0) {
        return errno == EINTR ? 0 : errno;
    }
    for (int index = 0; index < returned; ++index) {
#if defined(XOS_LINK_PROBE_EPOLL)
        const auto key = static_cast<std::uintptr_t>(events[index].data.u64);
#else
        const auto key = FromUserData(events[index].udata);
#endif
        if (key == 0) {
            char bytes[256];
            (void)read(read_->Get(), bytes, sizeof(bytes));
        } else {
            ready[count++] = {key};
        }
    }
#endif
    return 0;
}

/**
 * @brief Post a wake notification from a submitter or cancellation callback.
 */
void NativeLoop::Wake() const noexcept {
#if defined(_WIN32)
    PostQueuedCompletionStatus(port_, 0, 0, nullptr);
#else
    const char byte = 0;
    while (write(write_->Get(), &byte, 1) < 0 && errno == EINTR) {
    }
#endif
}

}  // namespace XOS::LinkProbe::Detail
