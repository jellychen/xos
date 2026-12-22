/**
 * @file io-wakeup.h
 * @brief Interrupts a kernel socket wait when work arrives from another thread.
 */

#ifndef XOS_LANHELLO_IO_WAKEUP_H
#define XOS_LANHELLO_IO_WAKEUP_H

#include "transport.h"

namespace XOS::LanHello::Detail {

/**
 * @brief Owns a nonblocking notification channel for the discovery reactor.
 */
class IoWakeup final {
public:

    /**
     * @brief Create a POSIX pipe or a Windows auto-reset event.
     * @throws std::system_error If the channel cannot be opened.
     */
    IoWakeup();

    IoWakeup(const IoWakeup&)            = delete;
    IoWakeup& operator=(const IoWakeup&) = delete;

    /**
     * @brief Close the channel after its users have released their references.
     */
    ~IoWakeup();

#ifdef XOS_LANHELLO_WINSOCK
    [[nodiscard]] HANDLE Handle() const noexcept {
        return event_;
    }
#else
    /**
     * @brief Borrow the pollable end of the channel for the lifetime of this object.
     * @return Descriptor to monitor for readability.
     */
    [[nodiscard]] SocketHandle Handle() const noexcept;
#endif

    /**
     * @brief Wake a waiting reactor. A full channel already guarantees a notification.
     */
    void Signal() const noexcept;

#ifndef XOS_LANHELLO_WINSOCK
    /**
     * @brief Consume pending notifications on the reactor thread.
     */
    void Drain() const noexcept;
#endif

private:

#ifdef XOS_LANHELLO_WINSOCK
    HANDLE event_ = nullptr;
#else
    /**
     * @brief Pollable reader and notifier.
     */
    SocketHandle reader_ = kInvalidSocket;
    SocketHandle writer_ = kInvalidSocket;
#endif
};

}  // namespace XOS::LanHello::Detail

#endif  // XOS_LANHELLO_IO_WAKEUP_H
