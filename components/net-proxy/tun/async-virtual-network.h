/**
 * @file async-virtual-network.h
 * @brief Provides split-phase packet I/O driven by the caller's event loop.
 */

#ifndef XOS_NET_PROXY_ASYNC_VIRTUAL_NETWORK_H
#define XOS_NET_PROXY_ASYNC_VIRTUAL_NETWORK_H

#include "packet-completions.h"
#include "virtual-network.h"

namespace XOS::NetProxy {

namespace Detail {
class PacketEventQueue;
}

/**
 * @brief Owns a packet channel with at most one queued read and one queued write.
 * @details Serialize all calls on the event-loop thread. Submission never waits. Drive events
 *          with Dispatch(). Buffers must remain valid until their completion or destruction.
 *          Destruction abandons queued operations without accessing their buffers.
 */
class AsyncVirtualNetwork final {
public:

    /**
     * @brief Check whether the build can wait for a device's native readiness source.
     * @return True when a queue backend is available. The device must also expose readiness.
     */
    [[nodiscard]] static bool IsSupported() noexcept;

    /**
     * @brief Open a native TUN with asynchronous event delivery.
     * @param options Native interface settings.
     * @return Owned channel or a native or unsupported error.
     * @throws std::bad_alloc If bookkeeping cannot be allocated.
     */
    [[nodiscard]] static Result<AsyncVirtualNetwork> Open(const NetworkOptions& options = {});

    /**
     * @brief Adopt a host-provided packet descriptor.
     * @param descriptor Transferred only on builds supporting both queues and descriptors.
     * @param name Display name copied by the device.
     * @return Owned channel or an adoption or event-queue error.
     * @throws std::bad_alloc If bookkeeping cannot be allocated.
     */
    [[nodiscard]] static Result<AsyncVirtualNetwork> AdoptDescriptor(
        int              descriptor,
        std::string_view name = "tun");

    /**
     * @brief Wrap an event-capable network, including Apple Packet Tunnel flows.
     * @param network Network transferred on success. Failure leaves the caller's owner intact.
     * @return Owned channel or an event-queue or unsupported error.
     * @throws std::bad_alloc If bookkeeping cannot be allocated.
     */
    [[nodiscard]] static Result<AsyncVirtualNetwork> Adopt(VirtualNetwork&& network);

    /**
     * @brief Transfer ownership of the channel and any queued operations.
     * @param other Channel to move from.
     */
    AsyncVirtualNetwork(AsyncVirtualNetwork&& other) noexcept;

    /**
     * @brief Abandon queued operations and release native resources.
     */
    ~AsyncVirtualNetwork();

    /**
     * @brief Queue a read of available packets without accessing the slots.
     * @param slots Separate caller-owned packet destinations, borrowed until completion.
     * @param deadline Latest time to wait for data. An expired deadline still tries once.
     * @return Success or an error such as device_or_resource_busy.
     */
    [[nodiscard]] Result<void> SubmitRead(
        std::span<PacketReadSlot> slots,
        Common::Deadline deadline = Common::Deadline::After(kDefaultPacketTimeout)) noexcept;

    /**
     * @brief Queue a write of available packets without accessing the views.
     * @param packets Packet views and their bytes, borrowed until completion.
     * @param deadline Latest time to wait for space. An expired deadline still tries once.
     * @return Success or an error such as device_or_resource_busy.
     */
    [[nodiscard]] Result<void> SubmitWrite(
        std::span<const PacketView> packets,
        Common::Deadline deadline = Common::Deadline::After(kDefaultPacketTimeout)) noexcept;

    /**
     * @brief Mark a pending read for an operation_canceled completion.
     */
    void CancelRead() noexcept;

    /**
     * @brief Mark a pending write for an operation_canceled completion.
     */
    void CancelWrite() noexcept;

    /**
     * @brief Process completions and wait on the native queue if needed.
     * @param deadline Latest time to wait in this call, independent of operation deadlines.
     * @return Completed operations. An empty result leaves pending operations queued.
     * @details Pass Deadline::TimePoint::min() to drive the channel without waiting.
     */
    [[nodiscard]] PacketCompletions Dispatch(
        Common::Deadline deadline = Common::Deadline((Common::Deadline::TimePoint::min)())) noexcept;

    /**
     * @brief Read packet and byte totals for successfully completed transfers.
     * @return Current traffic counters.
     */
    [[nodiscard]] TrafficStats GetTrafficStats() const noexcept;

private:

    /**
     * @brief Own a network and its native event queue.
     * @param network Validated packet channel transferred to this owner.
     * @param queue Ready native event queue transferred to this owner.
     */
    AsyncVirtualNetwork(
        VirtualNetwork&&                            network,
        std::unique_ptr<Detail::PacketEventQueue>&& queue) noexcept;

    /**
     * @brief Native packet endpoint and event queue watching it.
     */
    VirtualNetwork                            network_;
    std::unique_ptr<Detail::PacketEventQueue> queue_;

    /**
     * @brief Borrowed read and write storage while the corresponding deadline is present.
     */
    std::span<PacketReadSlot>       slots_;
    std::span<const PacketView>     packets_;
    std::optional<Common::Deadline> read_deadline_;
    std::optional<Common::Deadline> write_deadline_;

    /**
     * @brief Cancellation flags consumed by the next dispatch.
     */
    bool read_cancelled_  = false;
    bool write_cancelled_ = false;
};

}  // namespace XOS::NetProxy

#endif  // XOS_NET_PROXY_ASYNC_VIRTUAL_NETWORK_H
