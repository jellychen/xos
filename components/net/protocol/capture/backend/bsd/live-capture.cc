/**
 * @file live-capture.cc
 * @brief Reads network packets using a read-only BSD packet filter device.
 */

#include "protocol/capture/live-capture.h"
#include "protocol/capture/link.h"
#include "core/error.h"

#include "common/functional/scope-exit.h"
#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstring>
#include <system_error>
#include <utility>

#include <fcntl.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <net/bpf.h>
#include <net/if.h>
#include <sys/ioctl.h>
#include <unistd.h>

namespace Net::Detail {
namespace {

/**
 * @brief Report a failed operating system operation.
 * @param action Operation that failed.
 * @param code Saved errno from the failed call.
 * @throws Error With the operation and system message.
 */
[[noreturn]] void Fail(const char* action, int code) {
    const std::error_code error(code, std::system_category());
    throw Error(ErrorKind::TRANSPORT, std::string(action) + ": " + error.message(), error);
}

/**
 * @brief Open the cloning device or a free numbered BPF device.
 * @return Nonblocking, read-only file descriptor owned by the caller.
 * @throws Error If no accessible BPF device is available.
 */
int OpenDevice() {
    constexpr int kFlags = O_RDONLY | O_NONBLOCK | O_CLOEXEC;
    if (const auto fd = open("/dev/bpf", kFlags); fd >= 0) {
        return fd;
    }
    if (errno != ENOENT && errno != EBUSY) {
        Fail("Cannot open BPF capture device", errno);
    }
    for (unsigned index = 0; index < 256; ++index) {
        const auto device = "/dev/bpf" + std::to_string(index);
        if (const auto fd = open(device.c_str(), kFlags); fd >= 0) {
            return fd;
        }
        // Numbered devices are consecutive. Only an already-open device warrants a retry.
        if (errno != EBUSY) {
            Fail("Cannot open BPF capture device", errno);
        }
    }
    Fail("Cannot open a free BPF capture device", EBUSY);
}

/**
 * @brief Normalize native device link values to the portable link types.
 * @param native Datalink type returned by BIOCGDLT.
 * @return Layout of the frames received from the device.
 * @throws Error For an unsupported native frame layout.
 */
CaptureLink FromNative(unsigned native) {
    switch (native) {
    case DLT_EN10MB: return CaptureLink::ETHERNET;
    case DLT_NULL:   return CaptureLink::NULL_LOOPBACK;
    case DLT_RAW:    return CaptureLink::RAW_IP;
#ifdef DLT_LOOP
    case DLT_LOOP: return CaptureLink::LOOPBACK;
#endif
#ifdef DLT_IPV4
    case DLT_IPV4: return CaptureLink::IPV4;
#endif
#ifdef DLT_IPV6
    case DLT_IPV6: return CaptureLink::IPV6;
#endif
    default:
        throw Error(
            ErrorKind::TRANSPORT, "Unsupported BPF capture link type: " + std::to_string(native));
    }
}

/**
 * @brief Convert a kernel BPF timestamp to Unix microseconds without overflow.
 * @param seconds Seconds from the device header.
 * @param fraction Microsecond field from the device header.
 * @return Representable capture timestamp, saturated at its bounds.
 */
std::chrono::microseconds Timestamp(std::int64_t seconds, std::int64_t fraction) noexcept {
    using std::chrono::microseconds;
    constexpr auto kScale = 1'000'000;
    fraction              = std::clamp<std::int64_t>(fraction, 0, kScale - 1);
    if (seconds > (microseconds::max().count() - fraction) / kScale) {
        return microseconds::max();
    }
    if (seconds < microseconds::min().count() / kScale) {
        return microseconds::min();
    }
    return microseconds{seconds * kScale + fraction};
}

/**
 * @brief Owns a BPF device and the unread portion of its current kernel batch.
 */
class BpfCapture final : public LiveCapture {
public:

    /**
     * @brief Take ownership of a configured BPF device and allocate its required buffer.
     * @param fd Native device descriptor closed on destruction.
     * @param link Wire layout reported by the operating system.
     * @param capacity Buffer length requested by the driver, in bytes.
     */
    BpfCapture(int fd, CaptureLink link, std::size_t capacity)
        : fd_(fd), link_(link), buffer_(capacity) {
    }

    /**
     * @brief Close the owned capture device.
     */
    ~BpfCapture() override {
        close(fd_);
    }

    /**
     * @brief Decode up to 64 packets from nonblocking BPF batches.
     * @return First supported decoded observation or empty when none is ready.
     * @throws Error If the device fails or returns a malformed batch.
     */
    std::optional<CapturedPacket> Read() override {
        constexpr std::size_t kHeaderSize =
            offsetof(bpf_hdr, bh_hdrlen) + sizeof(bpf_hdr::bh_hdrlen);
        for (int scanned = 0; scanned < 64; ++scanned) {
            if (pending_.empty()) {
                const auto count = read(fd_, buffer_.data(), buffer_.size());
                if (count < 0) {
                    if (errno == EAGAIN || errno == EWOULDBLOCK) {
                        return std::nullopt;
                    }
                    if (errno == EINTR) {
                        continue;
                    }
                    Fail("Cannot read BPF capture device", errno);
                }
                if (count == 0) {
                    throw Error(ErrorKind::TRANSPORT, "BPF capture device stopped returning data");
                }
                pending_ = std::span(buffer_).first(static_cast<std::size_t>(count));
            }

            bpf_hdr header{};
            if (pending_.size() < kHeaderSize) {
                throw Error(ErrorKind::TRANSPORT, "Truncated BPF record header");
            }
            std::memcpy(&header, pending_.data(), kHeaderSize);
            if (header.bh_hdrlen < kHeaderSize || header.bh_hdrlen > pending_.size() ||
                header.bh_caplen > pending_.size() - header.bh_hdrlen ||
                header.bh_caplen > header.bh_datalen) {
                throw Error(ErrorKind::TRANSPORT, "Invalid BPF capture record size");
            }
            const auto size   = static_cast<std::size_t>(header.bh_hdrlen) + header.bh_caplen;
            const auto padded = size == pending_.size() ? size : BPF_WORDALIGN(size);
            if (padded > pending_.size()) {
                throw Error(ErrorKind::TRANSPORT, "Truncated BPF record padding");
            }
            const auto captured = std::min(header.bh_caplen, 4096u);
            const auto frame    = pending_.subspan(header.bh_hdrlen, captured);
            pending_            = pending_.subspan(padded);
            if (auto packet = DecodeCapturePacket(
                    link_,
                    frame,
                    header.bh_datalen,
                    Timestamp(header.bh_tstamp.tv_sec, header.bh_tstamp.tv_usec))) {
                return packet;
            }
        }
        return std::nullopt;
    }

private:

    /**
     * @brief Owned native descriptor and packet format selected for the capture.
     */
    int         fd_;
    CaptureLink link_;

    /**
     * @brief Native read buffer and its unconsumed portion, valid until the next read.
     */
    std::vector<std::uint8_t>     buffer_;
    std::span<const std::uint8_t> pending_;
};

}  // namespace

/**
 * @brief Enumerate native interfaces for BPF capture.
 * @return Names usable by OpenLiveCapture subject to link type and permissions.
 * @throws Error If native interface enumeration fails.
 */
std::vector<std::string> ListCaptureInterfaces() {
    auto* list = if_nameindex();
    if (list == nullptr) {
        Fail("Cannot list network interfaces", errno);
    }
    const auto release = XOS::Common::ScopeExit([list]() noexcept { if_freenameindex(list); });
    std::vector<std::string> names;
    for (auto* item = list; item->if_index != 0; ++item) {
        names.emplace_back(item->if_name);
    }
    return names;
}

/**
 * @brief Attach a nonblocking, non-promiscuous BPF source to a named interface.
 * @param name Native interface name.
 * @return Owned device ready to deliver frames.
 * @throws Error If the device, interface or packet layout cannot be used.
 */
std::unique_ptr<LiveCapture> OpenLiveCapture(const std::string& name) {
    if (name.size() >= IFNAMSIZ) {
        throw Error(ErrorKind::TRANSPORT, "Capture interface name is too long");
    }
    const auto fd             = OpenDevice();
    auto       closeOnFailure = XOS::Common::ScopeExit([fd]() noexcept { close(fd); });

    ifreq request{};
    std::memcpy(request.ifr_name, name.data(), name.size());
    unsigned immediate  = 1;
    unsigned capacity   = 0;
    unsigned nativeLink = 0;
    if (ioctl(fd, BIOCSETIF, &request) < 0 || ioctl(fd, BIOCIMMEDIATE, &immediate) < 0 ||
        ioctl(fd, BIOCGBLEN, &capacity) < 0 || ioctl(fd, BIOCGDLT, &nativeLink) < 0) {
        Fail("Cannot configure BPF capture device", errno);
    }
    if (capacity < sizeof(bpf_hdr) || capacity > 16 * 1024 * 1024) {
        throw Error(ErrorKind::TRANSPORT, "Unsupported BPF capture buffer size");
    }

    auto capture = std::make_unique<BpfCapture>(fd, FromNative(nativeLink), capacity);
    closeOnFailure.Release();
    return capture;
}

}  // namespace Net::Detail
