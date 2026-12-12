/**
 * @file apple-packet-flow.mm
 * @brief Adapts Apple Packet Tunnel callbacks to the portable deadline-based packet interface.
 */

#include "apple-packet-flow.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <string>

#include <fcntl.h>
#include <sys/socket.h>
#include <unistd.h>

#import <Foundation/Foundation.h>

namespace XOS::NetProxy {
namespace {

/**
 * @brief Keep the parameter opaque until the tvOS availability check has succeeded.
 */
using PacketFlow = NEPacketTunnelFlow*;

}  // namespace
}  // namespace XOS::NetProxy

#import <NetworkExtension/NetworkExtension.h>

namespace XOS::NetProxy {
namespace {

/**
 * @brief Retains one system read or one received batch across caller timeouts.
 */
struct PendingRead {
    /**
     * @brief Create a nonblocking notification pipe when the host permits it.
     */
    PendingRead() noexcept {
        if (pipe(notification_.data()) != 0) {
            notification_.fill(-1);
            return;
        }
        for (const int descriptor : notification_) {
            if (fcntl(descriptor, F_SETFL, O_NONBLOCK) == -1 ||
                fcntl(descriptor, F_SETFD, FD_CLOEXEC) == -1) {
                close(notification_[0]);
                close(notification_[1]);
                notification_.fill(-1);
                return;
            }
        }
    }

    /**
     * @brief Close the pipe once no callback or packet owner retains this state.
     */
    ~PendingRead() {
        for (const int descriptor : notification_) {
            if (descriptor != -1) {
                close(descriptor);
            }
        }
    }

    /**
     * @brief Publish one byte when the SDK completes a read.
     */
    void Signal() const noexcept {
        if (notification_[1] != -1) {
            const char ready = 1;
            while (write(notification_[1], &ready, 1) == -1 && errno == EINTR) {
            }
        }
    }

    /**
     * @brief Remove the notification after consuming the SDK batch.
     */
    void DrainSignal() const noexcept {
        if (notification_[0] != -1) {
            char ready;
            while (read(notification_[0], &ready, 1) == -1 && errno == EINTR) {
            }
        }
    }

    /**
     * @brief Pipe endpoints for delivering SDK readiness to kqueue.
     */
    std::array<int, 2> notification_{-1, -1};

    /**
     * @brief Protects the in-flight flag and received batch.
     */
    std::mutex mutex_;

    /**
     * @brief Wakes a caller after Apple delivers a batch.
     */
    std::condition_variable changed_;

    /**
     * @brief Received packet batch retained by ARC until its packets are consumed.
     */
    NSArray<NSData*>* packets_ = nil;

    /**
     * @brief Index of the next packet in the current batch.
     */
    NSUInteger next_ = 0;

    /**
     * @brief True when an Apple read is already outstanding.
     */
    bool waiting_ = false;

    /**
     * @brief Indicates that the SDK finished a read without supplying a packet.
     */
    bool completed_empty_ = false;
};

/**
 * @brief Owns a configured Apple packet flow with at most one buffered batch.
 */
class API_AVAILABLE(tvos(17.0)) ApplePacketDevice final : public PacketDevice {
public:

    /**
     * @brief Retain the extension's packet flow and initialize empty read state.
     * @param flow Configured packet flow retained by ARC.
     * @param name Device name copied into this object.
     * @throws std::bad_alloc If bookkeeping allocation fails.
     */
    ApplePacketDevice(NEPacketTunnelFlow* flow, std::string_view name)
        : flow_(flow), name_(name), read_(std::make_shared<PendingRead>()) {
    }

    /**
     * @brief Return the display name supplied by the host.
     * @return Stable name view for the lifetime of this object.
     */
    [[nodiscard]] std::string_view GetName() const noexcept override {
        return name_;
    }

    /**
     * @brief Expose the read notification posted by the native packet-flow callback.
     * @param write Select write readiness, which the SDK does not expose.
     * @return Borrowed pipe descriptor or -1 when unavailable.
     */
    [[nodiscard]] std::intptr_t GetReadinessSource(bool write) const noexcept override {
        return write ? -1 : read_->notification_[0];
    }

    /**
     * @brief Deliver one IP packet from an outstanding or new Apple read.
     * @param buffer Borrowed packet destination.
     * @param deadline Maximum time to wait for a system packet.
     * @return Packet size, message_size or timed_out.
     */
    [[nodiscard]] Result<std::size_t> ReadPacket(
        std::span<std::byte> buffer,
        Common::Deadline     deadline) noexcept override {
        PacketReadSlot slot{.buffer_ = buffer};
        const auto     received = ReadPackets(std::span(&slot, 1), deadline);
        if (!received) {
            return received;
        }
        return slot.error_ ? Result<std::size_t>::Failure(slot.error_)
                           : Result<std::size_t>::Success(slot.size_);
    }

    /**
     * @brief Drain a prefix of the available Apple packet batch under one lock.
     * @param slots Caller-owned packet destinations.
     * @param deadline Maximum wait until the first packet becomes available.
     * @return Number of consumed slots, or an error if no callback supplied packets.
     */
    [[nodiscard]] Result<std::size_t> ReadPackets(
        std::span<PacketReadSlot> slots,
        Common::Deadline          deadline) noexcept override {
        using PacketResult = Result<std::size_t>;
        if (slots.empty()) {
            return PacketResult::Success(0);
        }
        try {
            const auto       state = read_;
            std::unique_lock lock(state->mutex_);
            for (;;) {
                if (state->next_ < state->packets_.count) {
                    const auto count = std::min(slots.size(), state->packets_.count - state->next_);
                    @autoreleasepool {
                        for (auto& slot : slots.first(count)) {
                            NSData*    packet = state->packets_[state->next_++];
                            const auto size   = packet.length;
                            if (size > slot.buffer_.size()) {
                                slot.size_  = 0;
                                slot.error_ = std::make_error_code(std::errc::message_size);
                                continue;
                            }
                            if (size != 0) {
                                std::memcpy(slot.buffer_.data(), packet.bytes, size);
                            }
                            slot.size_ = size;
                            slot.error_.clear();
                        }
                    }
                    if (state->next_ == state->packets_.count) {
                        state->packets_ = nil;
                        state->next_    = 0;
                        state->DrainSignal();
                    }
                    return PacketResult::Success(count);
                }
                if (state->completed_empty_) {
                    state->completed_empty_ = false;
                    state->DrainSignal();
                    return PacketResult::Failure(
                        std::make_error_code(std::errc::resource_unavailable_try_again));
                }
                if (!state->waiting_) {
                    // Release the mutex across the SDK call, since a callback can run immediately.
                    state->waiting_ = true;
                    const std::weak_ptr weakState(state);
                    lock.unlock();
                    [flow_ readPacketsWithCompletionHandler:^(
                               NSArray<NSData*>* packets, NSArray<NSNumber*>* protocols) {
                      static_cast<void>(protocols);
                      if (const auto live = weakState.lock()) {
                          const std::lock_guard update(live->mutex_);
                          live->packets_         = packets;
                          live->next_            = 0;
                          live->waiting_         = false;
                          live->completed_empty_ = packets.count == 0;
                          live->Signal();
                          live->changed_.notify_one();
                      }
                    }];
                    lock.lock();
                    continue;
                }
                if (deadline.IsExpired() ||
                    !state->changed_.wait_until(
                        lock, deadline.GetTimePoint(), [&state] { return !state->waiting_; })) {
                    return PacketResult::Failure(std::make_error_code(std::errc::timed_out));
                }
            }
        } catch (const std::system_error& error) {
            return PacketResult::Failure(error.code());
        }
    }

    /**
     * @brief Submit a complete IP packet to the Apple flow.
     * @param packet Validated packet borrowed while copying it into NSData.
     * @param deadline Unused because NetworkExtension accepts or rejects a write immediately.
     * @return Success, or an I/O error if the flow rejected the packet.
     */
    [[nodiscard]] Result<void> WritePacket(
        std::span<const std::byte> packet,
        Common::Deadline           deadline) noexcept override {
        static_cast<void>(deadline);
        @autoreleasepool {
            const auto version = std::to_integer<unsigned>(packet.front()) >> 4;
            const int  family  = version == 6 ? AF_INET6 : AF_INET;
            NSData*    data    = [NSData dataWithBytes:packet.data() length:packet.size()];
            if (data == nil) {
                return Result<void>::Failure(std::make_error_code(std::errc::not_enough_memory));
            }
            if (![flow_ writePackets:@[ data ] withProtocols:@[ @(family) ]]) {
                return Result<void>::Failure(std::make_error_code(std::errc::io_error));
            }
        }
        return Result<void>::Success();
    }

private:

    /**
     * @brief Strong reference to the host-provided flow.
     */
    NEPacketTunnelFlow* flow_;

    /**
     * @brief Logical device name.
     */
    std::string name_;

    /**
     * @brief Shared state retained by an outstanding callback independently of this device.
     */
    std::shared_ptr<PendingRead> read_;
};

}  // namespace

/**
 * @brief Route an Apple extension flow through the common virtual-network interface.
 * @param flow Configured flow retained by the wrapper.
 * @param name Logical name to expose through GetName().
 * @return Owned network, invalid_argument for a missing flow, or operation_not_supported.
 * @throws std::bad_alloc If allocating the device or its counters fails.
 */
Result<VirtualNetwork> AdoptApplePacketFlow(PacketFlow flow, std::string_view name) {
    if (@available(tvOS 17.0, *)) {
        if (flow == nil) {
            return Result<VirtualNetwork>::Failure(
                std::make_error_code(std::errc::invalid_argument));
        }
        return VirtualNetwork::Adopt(std::make_unique<ApplePacketDevice>(flow, name));
    }
    return Result<VirtualNetwork>::Failure(
        std::make_error_code(std::errc::operation_not_supported));
}

}  // namespace XOS::NetProxy
