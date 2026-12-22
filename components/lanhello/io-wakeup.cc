/**
 * @file io-wakeup.cc
 * @brief Implements cross-thread wakeup without periodic polling for cancellation.
 */

#include "io-wakeup.h"
#include "network-error.h"

#include <array>
#include <cerrno>

#ifndef XOS_LANHELLO_WINSOCK
#include <fcntl.h>
#include <unistd.h>
#endif

namespace XOS::LanHello::Detail {

/**
 * @brief Open a nonblocking notification channel with handles excluded from child processes.
 * @throws std::system_error If no such channel can be created.
 */
IoWakeup::IoWakeup() {
#ifdef XOS_LANHELLO_WINSOCK
    // Initialize before the shared reactor completes construction so it shuts down first.
    EnsureWinsock();
    // Signals coalesce until the reactor wakes and checks all queued work.
    event_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!event_) {
        throw std::system_error(
            static_cast<int>(GetLastError()), std::system_category(), "LanHello: wake event");
    }
#else
    int handles[2];
    if (pipe(handles) != 0) {
        throw std::system_error(NetworkError(errno), "LanHello: open wake pipe");
    }
    for (const int handle : handles) {
        if (fcntl(handle, F_SETFL, O_NONBLOCK) < 0 || fcntl(handle, F_SETFD, FD_CLOEXEC) < 0) {
            const int error = errno;
            close(handles[0]);
            close(handles[1]);
            throw std::system_error(NetworkError(error), "LanHello: configure wake pipe");
        }
    }
    reader_ = handles[0];
    writer_ = handles[1];
#endif
}

/**
 * @brief Release the native notification channel.
 */
IoWakeup::~IoWakeup() {
#ifdef XOS_LANHELLO_WINSOCK
    CloseHandle(event_);
#else
    close(writer_);
    close(reader_);
#endif
}

#ifndef XOS_LANHELLO_WINSOCK
/**
 * @brief Expose the end that becomes readable on notification.
 * @return Borrowed native descriptor.
 */
SocketHandle IoWakeup::Handle() const noexcept {
    return reader_;
}
#endif

/**
 * @brief Signal the reactor without waiting for it to consume the notification.
 */
void IoWakeup::Signal() const noexcept {
#ifdef XOS_LANHELLO_WINSOCK
    SetEvent(event_);
#else
    constexpr char kByte = 0;
    while (write(writer_, &kByte, 1) < 0 && errno == EINTR) {
    }
#endif
}

#ifndef XOS_LANHELLO_WINSOCK
/**
 * @brief Clear enough notifications for one event-loop iteration.
 */
void IoWakeup::Drain() const noexcept {
    std::array<char, 256> bytes;
    // Keep the drain bounded if other threads continue to post while the loop wakes.
    for (unsigned pass = 0; pass < 16; ++pass) {
        const auto count = read(reader_, bytes.data(), bytes.size());
        if (count < 0 && errno != EINTR) {
            return;
        }
    }
}
#endif

}  // namespace XOS::LanHello::Detail
