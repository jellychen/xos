/**
 * @file virtual-network.cc
 * @brief Validates packet boundaries and counts successful virtual interface traffic.
 */

#include "virtual-network.h"

#include "network-backend.h"

#include <algorithm>
#include <atomic>
#include <utility>

namespace XOS::NetProxy::Detail {

/**
 * @brief Spacing between counters written independently by the reader and writer.
 * @details Covers cache lines up to 128 bytes, including those on Apple Silicon.
 */
constexpr std::size_t kCounterAlignment = 128;

/**
 * @brief Tracks lifetime totals updated by one reader and one writer.
 */
struct TrafficCounters {
    /**
     * @brief Read-side packet total sampled by GetTrafficStats().
     */
    alignas(kCounterAlignment) std::atomic<std::uint64_t> packets_from_system_{0};

    /**
     * @brief Read-side IP byte total sampled by GetTrafficStats().
     */
    std::atomic<std::uint64_t> bytes_from_system_{0};

    /**
     * @brief Write-side packet total sampled by GetTrafficStats().
     */
    alignas(kCounterAlignment) std::atomic<std::uint64_t> packets_to_system_{0};

    /**
     * @brief Write-side IP byte total sampled by GetTrafficStats().
     */
    std::atomic<std::uint64_t> bytes_to_system_{0};
};

}  // namespace XOS::NetProxy::Detail

namespace XOS::NetProxy {
namespace {

/**
 * @brief Smallest valid IPv4 header size, in bytes.
 */
constexpr std::size_t kMinimumPacketSize = 20;

/**
 * @brief Read an unsigned network-order 16-bit header field.
 * @param packet Packet verified to contain the requested field.
 * @param offset Byte offset of the field.
 * @return Unsigned field value.
 */
std::size_t ReadLength(std::span<const std::byte> packet, std::size_t offset) noexcept {
    return (std::to_integer<std::size_t>(packet[offset]) << 8) |
           std::to_integer<std::size_t>(packet[offset + 1]);
}

/**
 * @brief Validate one IP packet boundary using its base header.
 * @param packet Candidate packet with its IP header.
 * @return Success or an error distinguishing truncation from an invalid header.
 */
std::error_code CheckPacket(std::span<const std::byte> packet) noexcept {
    if (packet.size() < kMinimumPacketSize || packet.size() > kMaximumPacketSize) {
        return std::make_error_code(std::errc::message_size);
    }

    // The encoded length detects truncated reads and trailing bytes.
    const auto  first  = std::to_integer<unsigned>(packet.front());
    std::size_t length = 0;
    switch (first >> 4) {
    case 4: {
        const auto headerLength = (first & 15U) * 4;
        length                  = ReadLength(packet, 2);
        if (headerLength < kMinimumPacketSize || length < headerLength) {
            return std::make_error_code(std::errc::illegal_byte_sequence);
        }
        break;
    }
    case 6:  length = 40 + ReadLength(packet, 4); break;
    default: return std::make_error_code(std::errc::protocol_not_supported);
    }
    return length == packet.size() ? std::error_code{}
                                   : std::make_error_code(std::errc::message_size);
}

}  // namespace

/**
 * @brief Report whether this build can create a virtual interface directly.
 * @return True when the selected native implementation supports opening interfaces.
 */
bool VirtualNetwork::IsSupported() noexcept {
    return Detail::SupportsVirtualNetwork();
}

/**
 * @brief Validate common options and wrap a native packet device.
 * @param options Name, MTU, optional address, and platform-specific driver path.
 * @return Owned interface or a typed validation or platform error.
 * @throws std::bad_alloc If either device or counter allocation fails.
 */
Result<VirtualNetwork> VirtualNetwork::Open(const NetworkOptions& options) {
    if (options.mtu_ < 1280 || options.name_.find('\0') != std::string::npos ||
        options.address_.find('\0') != std::string::npos) {
        return Result<VirtualNetwork>::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    auto device = Detail::OpenVirtualNetwork(options);
    if (!device) {
        return Result<VirtualNetwork>::Failure(device.GetError());
    }
    return Adopt(std::move(device).GetValue());
}

/**
 * @brief Wrap an externally created device in the common packet interface.
 * @param device Device transferred into this call.
 * @return Owned network or invalid_argument for a null device.
 * @throws std::bad_alloc If counter storage cannot be allocated.
 */
Result<VirtualNetwork> VirtualNetwork::Adopt(std::unique_ptr<PacketDevice> device) {
    if (!device) {
        return Result<VirtualNetwork>::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    return Result<VirtualNetwork>::Success(VirtualNetwork(std::move(device)));
}

/**
 * @brief Wrap a descriptor provided by an authorized POSIX application host.
 * @param descriptor Owned unframed TUN descriptor.
 * @param name Name copied by the backend.
 * @return Owned network or a platform error.
 * @throws std::bad_alloc If either device or counter allocation fails.
 */
Result<VirtualNetwork> VirtualNetwork::AdoptDescriptor(int descriptor, std::string_view name) {
    auto device = Detail::AdoptVirtualNetworkDescriptor(descriptor, name);
    if (!device) {
        return Result<VirtualNetwork>::Failure(device.GetError());
    }
    return Adopt(std::move(device).GetValue());
}

/**
 * @brief Retain a packet device and initialize the counters to zero.
 * @param device Packet device to own.
 * @throws std::bad_alloc If allocation of the counters fails.
 */
VirtualNetwork::VirtualNetwork(std::unique_ptr<PacketDevice>&& device)
    : device_(std::move(device)), counters_(std::make_unique<Detail::TrafficCounters>()) {
}

/**
 * @brief Transfer the open device and the associated counters.
 * @param other Interface to move from.
 */
VirtualNetwork::VirtualNetwork(VirtualNetwork&& other) noexcept = default;

/**
 * @brief Release the packet device.
 */
VirtualNetwork::~VirtualNetwork() = default;

/**
 * @brief Read the stable interface name from the backend.
 * @return Borrowed name or an empty view if the device was moved out.
 */
std::string_view VirtualNetwork::GetName() const noexcept {
    return device_ ? device_->GetName() : std::string_view{};
}

/**
 * @brief Read a complete packet and account for it after validating its header.
 * @param buffer Output storage borrowed during the read.
 * @param deadline Deadline passed to the device.
 * @return Packet size or a backend or IP boundary error.
 */
Result<std::size_t> VirtualNetwork::ReadPacket(
    std::span<std::byte> buffer,
    Common::Deadline     deadline) noexcept {
    if (!device_) {
        return Result<std::size_t>::Failure(std::make_error_code(std::errc::bad_file_descriptor));
    }
    if (buffer.size() < kMinimumPacketSize) {
        return Result<std::size_t>::Failure(std::make_error_code(std::errc::message_size));
    }
    const auto result = device_->ReadPacket(buffer, deadline);
    if (!result) {
        return result;
    }

    // A host that reports more bytes than it wrote has violated the packet-device contract.
    const auto size = result.GetValue();
    if (size > buffer.size()) {
        return Result<std::size_t>::Failure(std::make_error_code(std::errc::message_size));
    }
    if (const auto error = CheckPacket(buffer.first(size)); error) {
        return Result<std::size_t>::Failure(error);
    }

    counters_->bytes_from_system_.fetch_add(size, std::memory_order_relaxed);
    counters_->packets_from_system_.fetch_add(1, std::memory_order_relaxed);
    return result;
}

/**
 * @brief Read directly into caller storage and return the occupied portion of that storage.
 * @param buffer Destination for one IP packet.
 * @param deadline Monotonic wait limit.
 * @return Borrowed packet bytes or the original read error.
 */
Result<std::span<const std::byte>> VirtualNetwork::ReadPacketView(
    std::span<std::byte> buffer,
    Common::Deadline     deadline) noexcept {
    using PacketResult  = Result<std::span<const std::byte>>;
    const auto received = ReadPacket(buffer, deadline);
    if (!received) {
        return PacketResult::Failure(received.GetError());
    }
    return PacketResult::Success(buffer.first(received.GetValue()));
}

/**
 * @brief Write a validated packet and account for it if the native write succeeds.
 * @param packet Complete IP packet borrowed during the write.
 * @param deadline Deadline passed to the device.
 * @return Success or a backend or IP boundary error.
 */
Result<void> VirtualNetwork::WritePacket(
    std::span<const std::byte> packet,
    Common::Deadline           deadline) noexcept {
    if (!device_) {
        return Result<void>::Failure(std::make_error_code(std::errc::bad_file_descriptor));
    }
    if (const auto error = CheckPacket(packet); error) {
        return Result<void>::Failure(error);
    }
    const auto result = device_->WritePacket(packet, deadline);
    if (result) {
        counters_->bytes_to_system_.fetch_add(packet.size(), std::memory_order_relaxed);
        counters_->packets_to_system_.fetch_add(1, std::memory_order_relaxed);
    }
    return result;
}

/**
 * @brief Read available packets, validate each slot and publish successful receive totals.
 * @param slots Borrowed destinations with distinct buffers.
 * @param deadline Maximum wait when no packet is ready.
 * @return Processed slot count or a batch-level error.
 */
Result<std::size_t> VirtualNetwork::ReadPackets(
    std::span<PacketReadSlot> slots,
    Common::Deadline          deadline) noexcept {
    using CountResult = Result<std::size_t>;
    if (!device_) {
        return CountResult::Failure(std::make_error_code(std::errc::bad_file_descriptor));
    }
    slots = slots.first(std::min(slots.size(), kMaximumPacketBatchSize));
    if (slots.empty()) {
        return CountResult::Success(0);
    }
    for (const auto& slot : slots) {
        if (slot.buffer_.size() < kMinimumPacketSize) {
            return CountResult::Failure(std::make_error_code(std::errc::message_size));
        }
    }

    const auto received = device_->ReadPackets(slots, deadline);
    if (!received) {
        return received;
    }
    if (received.GetValue() > slots.size()) {
        return CountResult::Failure(std::make_error_code(std::errc::io_error));
    }

    // Count valid slots and preserve errors alongside other packets from the same backend call.
    std::uint64_t packets = 0;
    std::uint64_t bytes   = 0;
    for (auto& slot : slots.first(received.GetValue())) {
        if (!slot.error_) {
            slot.error_ = slot.size_ <= slot.buffer_.size()
                              ? CheckPacket(slot.buffer_.first(slot.size_))
                              : std::make_error_code(std::errc::message_size);
        }
        if (slot.error_) {
            slot.size_ = 0;
        } else {
            ++packets;
            bytes += slot.size_;
        }
    }
    if (packets != 0) {
        counters_->bytes_from_system_.fetch_add(bytes, std::memory_order_relaxed);
        counters_->packets_from_system_.fetch_add(packets, std::memory_order_relaxed);
    }
    return received;
}

/**
 * @brief Send a bounded batch and count the confirmed prefix.
 * @param packets Borrowed packet views in send order.
 * @param deadline Maximum wait when no packet can be queued.
 * @return Confirmed packet count and any validation or backend error.
 */
PacketWriteResult VirtualNetwork::WritePackets(
    std::span<const PacketView> packets,
    Common::Deadline            deadline) noexcept {
    if (!device_) {
        return {0, std::make_error_code(std::errc::bad_file_descriptor)};
    }
    packets = packets.first(std::min(packets.size(), kMaximumPacketBatchSize));
    if (packets.empty()) {
        return {};
    }

    // Check the entire submitted batch before the backend can enqueue any part of it.
    std::uint64_t bytes = 0;
    for (const auto packet : packets) {
        if (const auto error = CheckPacket(packet); error) {
            return {0, error};
        }
        bytes += packet.size();
    }
    const auto written = device_->WritePackets(packets, deadline);
    if (written.packets_written_ > packets.size()) {
        return {0, std::make_error_code(std::errc::io_error)};
    }
    if (written.packets_written_ != 0) {
        for (const auto unsent : packets.subspan(written.packets_written_)) {
            bytes -= unsent.size();
        }
        counters_->bytes_to_system_.fetch_add(bytes, std::memory_order_relaxed);
        counters_->packets_to_system_.fetch_add(
            written.packets_written_, std::memory_order_relaxed);
    }
    return written;
}

/**
 * @brief Sample all four independently updated traffic totals.
 * @return Approximate concurrent snapshot or zero totals when moved from.
 */
TrafficStats VirtualNetwork::GetTrafficStats() const noexcept {
    if (!counters_) {
        return {};
    }
    return {
        counters_->packets_from_system_.load(std::memory_order_relaxed),
        counters_->bytes_from_system_.load(std::memory_order_relaxed),
        counters_->packets_to_system_.load(std::memory_order_relaxed),
        counters_->bytes_to_system_.load(std::memory_order_relaxed),
    };
}

}  // namespace XOS::NetProxy
