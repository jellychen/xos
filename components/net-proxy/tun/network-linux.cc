/**
 * @file network-linux.cc
 * @brief Creates an exclusive Linux TUN interface and configures its connected subnet.
 */

#include "network-backend.h"

#include "linux-batch-ring.h"
#include "posix-device.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <charconv>
#include <cstring>
#include <utility>

#include <arpa/inet.h>
#include <fcntl.h>
#include <linux/if_tun.h>
#include <linux/rtnetlink.h>
#include <net/if.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/time.h>

namespace XOS::NetProxy::Detail {
namespace {

/**
 * @brief Carries a single address and its local-address attribute to rtnetlink.
 */
struct AddressRequest {
    /**
     * @brief Netlink message envelope.
     */
    nlmsghdr header_;

    /**
     * @brief Family, prefix and interface index for the new address.
     */
    ifaddrmsg address_;

    /**
     * @brief IFA_LOCAL attribute describing the address bytes.
     */
    rtattr attribute_;

    /**
     * @brief Network-order IPv4 or IPv6 address.
     */
    std::array<unsigned char, 16> bytes_;
};

/**
 * @brief Small batches use direct descriptor I/O to avoid ring setup or submission overhead.
 */
constexpr std::size_t kNativeBatchThreshold = 8;

/**
 * @brief Preserve scalar TUN behavior while submitting full batches on dedicated Linux rings.
 */
class LinuxTunDevice final : public PacketDevice {
public:

    /**
     * @brief Take ownership of the nonblocking TUN without allocating ring resources yet.
     * @param descriptor Exclusive TUN descriptor transferred to the scalar device.
     * @param name Kernel-assigned interface name.
     * @throws std::bad_alloc If the interface name cannot be copied.
     */
    LinuxTunDevice(PosixDescriptor&& descriptor, std::string_view name)
        : descriptor_(descriptor.Get()), device_(std::move(descriptor), name) {
    }

    /**
     * @brief Return the current interface name.
     * @return Borrowed name owned by the device.
     */
    std::string_view GetName() const noexcept override {
        return device_.GetName();
    }

    /**
     * @brief Read one packet directly.
     * @param buffer Caller-owned destination.
     * @param deadline Maximum wait for data.
     * @return Packet size or read error.
     */
    Result<std::size_t> ReadPacket(std::span<std::byte> buffer, Common::Deadline deadline) noexcept
        override {
        if (read_uncertain_) {
            return Result<std::size_t>::Failure(
                std::make_error_code(std::errc::state_not_recoverable));
        }
        return device_.ReadPacket(buffer, deadline);
    }

    /**
     * @brief Write a single packet directly.
     * @param packet Validated caller-owned packet.
     * @param deadline Maximum wait for queue space.
     * @return Success or a write error.
     */
    Result<void> WritePacket(PacketView packet, Common::Deadline deadline) noexcept override {
        if (write_uncertain_) {
            return Result<void>::Failure(std::make_error_code(std::errc::state_not_recoverable));
        }
        return device_.WritePacket(packet, deadline);
    }

    /**
     * @brief Copy completed receives into slots in kernel dequeue order.
     * @param slots Distinct caller-owned receive buffers.
     * @param deadline Maximum wait for the first packet if the queue is empty.
     * @return Consumed slots, including per-slot errors, or a batch-level error.
     */
    Result<std::size_t> ReadPackets(
        std::span<PacketReadSlot> slots,
        Common::Deadline          deadline) noexcept override {
        using CountResult = Result<std::size_t>;
        if (read_uncertain_) {
            return CountResult::Failure(std::make_error_code(std::errc::state_not_recoverable));
        }
        if (slots.size() < kNativeBatchThreshold || !read_.TryEnable()) {
            return device_.ReadPackets(slots, deadline);
        }
        const auto count = std::min(slots.size(), kLinuxBatchCapacity);
        std::array<std::size_t, kLinuxBatchCapacity> lengths;
        std::array<int, kLinuxBatchCapacity>         results;
        std::size_t                                  maximum = 0;
        for (const auto& slot : slots.first(count)) {
            maximum = std::max(maximum, slot.buffer_.size());
        }
        // Every request can fill any slot after an empty completion. The extra byte rejects
        // truncation even when the visible bytes encode a self-consistent shorter packet.
        const auto stride = std::min(maximum, kMaximumPacketSize) + 1;
        std::fill_n(lengths.begin(), count, stride);
        const auto error = read_.Submit(
            descriptor_,
            std::span(lengths).first(count),
            std::span(results).first(count),
            stride,
            false);
        if (error) {
            if (error == std::errc::operation_not_supported) {
                return device_.ReadPackets(slots, deadline);
            }
            read_uncertain_ = true;
            return CountResult::Failure(error);
        }

        // An arrival can race with a nonblocking miss. Compact those gaps without reordering.
        std::size_t received = 0;
        for (std::size_t index = 0; index < count; ++index) {
            const int result = results[index];
            if (result == -EAGAIN || result == -EINTR) {
                continue;
            }
            auto& slot = slots[received++];
            slot.size_ = 0;
            if (result <= 0) {
                slot.error_ = result == 0 ? std::make_error_code(std::errc::not_connected)
                                          : std::error_code(-result, std::generic_category());
                continue;
            }
            const auto size = static_cast<std::size_t>(result);
            if (size > std::min(slot.buffer_.size(), kMaximumPacketSize)) {
                slot.error_ = std::make_error_code(std::errc::message_size);
                continue;
            }
            std::memcpy(slot.buffer_.data(), read_.GetBuffer(index, stride), size);
            slot.size_ = size;
            slot.error_.clear();
        }
        if (received != 0) {
            return CountResult::Success(received);
        }
        if (deadline.IsExpired()) {
            return CountResult::Failure(std::make_error_code(std::errc::timed_out));
        }
        // Use the poll-based scalar backend to wait for the next arrival without spinning.
        return device_.ReadPackets(slots.first(1), deadline);
    }

    /**
     * @brief Submit a linked write chain so failures leave a precise confirmed prefix.
     * @param packets Validated packet views.
     * @param deadline Maximum wait if the queue cannot accept the first packet.
     * @return Confirmed prefix and any native error.
     */
    PacketWriteResult WritePackets(
        std::span<const PacketView> packets,
        Common::Deadline            deadline) noexcept override {
        if (write_uncertain_) {
            return {0, std::make_error_code(std::errc::state_not_recoverable)};
        }
        if (packets.size() < kNativeBatchThreshold || !write_.TryEnable()) {
            return device_.WritePackets(packets, deadline);
        }
        packets = packets.first(std::min(packets.size(), kLinuxBatchCapacity));
        std::array<std::size_t, kLinuxBatchCapacity> lengths;
        std::array<int, kLinuxBatchCapacity>         results;
        std::size_t                                  stride = 0;
        for (std::size_t index = 0; index < packets.size(); ++index) {
            lengths[index] = packets[index].size();
            stride         = std::max(stride, lengths[index]);
        }
        for (std::size_t index = 0; index < packets.size(); ++index) {
            std::memcpy(write_.GetBuffer(index, stride), packets[index].data(), lengths[index]);
        }
        const auto error = write_.Submit(
            descriptor_,
            std::span(lengths).first(packets.size()),
            std::span(results).first(packets.size()),
            stride,
            true);
        if (error) {
            if (error == std::errc::operation_not_supported) {
                return device_.WritePackets(packets, deadline);
            }
            write_uncertain_ = true;
            return {0, error};
        }

        for (std::size_t index = 0; index < packets.size(); ++index) {
            const int result = results[index];
            if (result == static_cast<int>(lengths[index])) {
                continue;
            }
            const auto suffix = std::span(results).first(packets.size()).subspan(index + 1);
            if (!std::all_of(suffix.begin(), suffix.end(), [](int completion) {
                    return completion == -ECANCELED;
                })) {
                write_uncertain_ = true;
                return {index, std::make_error_code(std::errc::state_not_recoverable)};
            }
            if (index == 0 && (result == -EAGAIN || result == -EINTR)) {
                return device_.WritePackets(packets, deadline);
            }
            return {
                index,
                result < 0 ? std::error_code(-result, std::generic_category())
                           : std::make_error_code(std::errc::io_error)};
        }
        return {packets.size(), {}};
    }

private:

    /**
     * @brief Non-owning descriptor and its portable owner.
     */
    int         descriptor_;
    PosixDevice device_;

    /**
     * @brief Separate receive and send rings so a reader and a writer can proceed concurrently.
     */
    LinuxBatchRing read_;
    LinuxBatchRing write_;

    /**
     * @brief Latches an indeterminate submission so that later calls cannot replay it.
     */
    bool read_uncertain_  = false;
    bool write_uncertain_ = false;
};

/**
 * @brief Extract the current POSIX failure.
 * @return Native errno code.
 */
std::error_code LastError() noexcept {
    return {errno, std::generic_category()};
}

/**
 * @brief Assign a CIDR address without invoking a subprocess.
 * @param index Kernel interface index.
 * @param cidr Numeric IPv4 or IPv6 address and its nonzero prefix length.
 * @return Success or a malformed-address or rtnetlink error.
 * @throws std::bad_alloc If copying the numeric address fails.
 */
std::error_code SetAddress(unsigned index, const std::string& cidr) {
    const auto slash = cidr.find('/');
    if (slash == std::string::npos) {
        return std::make_error_code(std::errc::invalid_argument);
    }
    const auto     host   = cidr.substr(0, slash);
    const int      family = host.find(':') == std::string::npos ? AF_INET : AF_INET6;
    const unsigned width  = family == AF_INET ? 4 : 16;
    unsigned       prefix = 0;
    const auto     end    = cidr.data() + cidr.size();
    const auto     parsed = std::from_chars(cidr.data() + slash + 1, end, prefix);
    AddressRequest request{};
    if (parsed.ec != std::errc{} || parsed.ptr != end || prefix == 0 || prefix > width * 8 ||
        inet_pton(family, host.c_str(), request.bytes_.data()) != 1) {
        return std::make_error_code(std::errc::invalid_argument);
    }

    request.header_.nlmsg_len   = static_cast<unsigned>(offsetof(AddressRequest, bytes_)) + width;
    request.header_.nlmsg_type  = RTM_NEWADDR;
    request.header_.nlmsg_flags = NLM_F_REQUEST | NLM_F_ACK | NLM_F_CREATE | NLM_F_EXCL;
    request.header_.nlmsg_seq   = 1;
    request.address_.ifa_family = static_cast<unsigned char>(family);
    request.address_.ifa_prefixlen = static_cast<unsigned char>(prefix);
    request.address_.ifa_index     = index;
    request.attribute_.rta_len     = static_cast<unsigned short>(RTA_LENGTH(width));
    request.attribute_.rta_type    = IFA_LOCAL;

    // A dedicated connected route socket accepts the response only from the kernel.
    const PosixDescriptor netlink(socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC, NETLINK_ROUTE));
    if (netlink.Get() == -1) {
        return LastError();
    }
    const timeval timeout{2, 0};
    sockaddr_nl   kernel{};
    kernel.nl_family = AF_NETLINK;
    if (setsockopt(netlink.Get(), SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) == -1 ||
        connect(netlink.Get(), reinterpret_cast<const sockaddr*>(&kernel), sizeof(kernel)) == -1 ||
        send(netlink.Get(), &request, request.header_.nlmsg_len, 0) == -1) {
        return LastError();
    }
    std::array<unsigned char, 512> reply{};
    const auto                     size = recv(netlink.Get(), reply.data(), reply.size(), 0);
    if (size < 0) {
        return errno == EAGAIN ? std::make_error_code(std::errc::timed_out) : LastError();
    }
    if (size < static_cast<ssize_t>(NLMSG_LENGTH(sizeof(nlmsgerr)))) {
        return std::make_error_code(std::errc::protocol_error);
    }
    nlmsghdr header{};
    nlmsgerr status{};
    std::memcpy(&header, reply.data(), sizeof(header));
    std::memcpy(&status, reply.data() + NLMSG_HDRLEN, sizeof(status));
    if (header.nlmsg_type != NLMSG_ERROR || header.nlmsg_seq != request.header_.nlmsg_seq ||
        header.nlmsg_len < NLMSG_LENGTH(sizeof(status)) ||
        header.nlmsg_len > static_cast<unsigned long>(size) || status.error > 0 ||
        status.error < -4095) {
        return std::make_error_code(std::errc::protocol_error);
    }
    return {-status.error, std::generic_category()};
}

}  // namespace

/**
 * @brief Report that Linux provides a direct TUN backend.
 * @return True. Device existence and administrative capability are checked by Open().
 */
bool SupportsVirtualNetwork() noexcept {
    return true;
}

/**
 * @brief Create a new nonpersistent TUN interface.
 * @param options Interface name, MTU and optional CIDR address.
 * @return Owned packet endpoint or a validation or configuration error.
 * @throws std::bad_alloc If the native device or its address cannot be stored.
 */
Result<std::unique_ptr<PacketDevice>> OpenVirtualNetwork(const NetworkOptions& options) {
    using DeviceResult = Result<std::unique_ptr<PacketDevice>>;
    if (options.name_.size() >= IFNAMSIZ ||
        options.name_.find_first_of("%/: \t\r\n") != std::string::npos ||
        !options.driver_path_.empty()) {
        return DeviceResult::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    const PosixDescriptor control(socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0));
    if (control.Get() == -1) {
        return DeviceResult::Failure(LastError());
    }
    PosixDescriptor tun(open("/dev/net/tun", O_RDWR | O_CLOEXEC | O_NONBLOCK));
    if (tun.Get() == -1) {
        return DeviceResult::Failure(LastError());
    }
    ifreq      request{};
    const auto name =
        options.name_.empty() ? std::string_view("xos%d") : std::string_view(options.name_);
    std::memcpy(request.ifr_name, name.data(), name.size());
    request.ifr_flags = static_cast<short>(IFF_TUN | IFF_NO_PI | IFF_TUN_EXCL);
    if (ioctl(tun.Get(), TUNSETIFF, &request) == -1) {
        return DeviceResult::Failure(LastError());
    }

    // Failed setup closes the exclusive nonpersistent TUN and removes any attached subnet.
    request.ifr_mtu = options.mtu_;
    if (ioctl(control.Get(), SIOCSIFMTU, &request) == -1 ||
        ioctl(control.Get(), SIOCGIFFLAGS, &request) == -1) {
        return DeviceResult::Failure(LastError());
    }
    request.ifr_flags |= IFF_UP;
    if (ioctl(control.Get(), SIOCSIFFLAGS, &request) == -1) {
        return DeviceResult::Failure(LastError());
    }
    if (!options.address_.empty()) {
        const unsigned index = if_nametoindex(request.ifr_name);
        if (index == 0) {
            return DeviceResult::Failure(LastError());
        }
        if (const auto error = SetAddress(index, options.address_); error) {
            return DeviceResult::Failure(error);
        }
    }
    if (options.enable_native_batching_) {
        return DeviceResult::Success(
            std::make_unique<LinuxTunDevice>(std::move(tun), request.ifr_name));
    }
    return DeviceResult::Success(std::make_unique<PosixDevice>(std::move(tun), request.ifr_name));
}

}  // namespace XOS::NetProxy::Detail
