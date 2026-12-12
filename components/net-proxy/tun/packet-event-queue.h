/**
 * @file packet-event-queue.h
 * @brief Waits for readiness of a borrowed native packet channel.
 */

#ifndef XOS_NET_PROXY_PACKET_EVENT_QUEUE_H
#define XOS_NET_PROXY_PACKET_EVENT_QUEUE_H

#include "../result.h"

#include "common/time/deadline.h"

#include <cstdint>
#include <memory>

namespace XOS::NetProxy::Detail {

struct PacketEventQueueState;

/**
 * @brief Waits through epoll, kqueue, poll or an I/O completion queue without a worker thread.
 */
class PacketEventQueue final {
public:

    /**
     * @brief Query compiled readiness support without opening any handles.
     * @return True for a supported readiness backend.
     */
    [[nodiscard]] static bool IsSupported() noexcept;

    /**
     * @brief Allocate an event queue for the selected native packet source.
     * @param source Borrowed POSIX descriptor or Windows event.
     * @return Owned queue or a native or unsupported error.
     * @throws std::bad_alloc If bookkeeping cannot be allocated.
     */
    [[nodiscard]] static Result<std::unique_ptr<PacketEventQueue>> Open(std::intptr_t source);

    /**
     * @brief Stop notifications and release the native queue.
     */
    ~PacketEventQueue();

    /**
     * @brief Collect a native readiness event or return when the deadline arrives.
     * @param read Watch for readable packets.
     * @param write Watch for writable space.
     * @param deadline Monotonic bound on this wait.
     * @return Empty code on readiness or expiry, or a native error.
     */
    [[nodiscard]] std::error_code Wait(bool read, bool write, Common::Deadline deadline) noexcept;

private:

    /**
     * @brief Take ownership of an initialized platform queue.
     * @param state Native queue resources.
     */
    explicit PacketEventQueue(std::unique_ptr<PacketEventQueueState>&& state) noexcept;

    /**
     * @brief Platform queue and its readiness registration.
     */
    std::unique_ptr<PacketEventQueueState> state_;
};

}  // namespace XOS::NetProxy::Detail

#endif  // XOS_NET_PROXY_PACKET_EVENT_QUEUE_H
