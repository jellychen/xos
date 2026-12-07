/**
 * @file packet-sniffer.cc
 * @brief Decodes ARP and ICMP from bounded libpcap reads.
 */

#include "packet-sniffer.h"
#include "link-payload.h"
#include "../../core/callback-pool.h"
#include "../../core/curl-support.h"
#include "../../core/io-payload.h"
#include "../../core/io-task.h"
#include "../../core/io-wait.h"
#include <common/functional/scope-exit.h>
#include <common/memory/endian.h>

#include <pcap/pcap.h>

#include <algorithm>
#include <atomic>
#include <deque>
#include <span>
#include <thread>

namespace Net {
namespace {

using Bytes  = std::span<const std::uint8_t>;
using Clock  = std::chrono::steady_clock;
using Handle = std::unique_ptr<pcap_t, decltype(&pcap_close)>;

/**
 * @brief Check whether the decoder understands a libpcap link type.
 * @param linkType Active link type from libpcap.
 * @return True when packet decoding is available.
 */
bool SupportsLink(int linkType) {
    switch (linkType) {
    case DLT_EN10MB:
    case DLT_LINUX_SLL:
#ifdef DLT_LINUX_SLL2
    case DLT_LINUX_SLL2:
#endif
    case DLT_NULL:
    case DLT_LOOP:
    case DLT_RAW:
    case DLT_IPV4:
    case DLT_IPV6: return true;
    default:       return false;
    }
}

/**
 * @brief Remove the link header and dispatch to the relevant protocol decoder.
 * @param linkType libpcap link type.
 * @param bytes Captured frame bytes.
 * @return Decoded protocol data if this is a supported packet.
 */
std::optional<CapturedPacket::Payload> Decode(int linkType, Bytes bytes) {
    std::size_t offset;
    std::size_t typeOffset;
    switch (linkType) {
    case DLT_EN10MB: return PacketDecoder::DecodeEthernet(bytes);
    case DLT_LINUX_SLL:
        offset     = 16;
        typeOffset = 14;
        break;
#ifdef DLT_LINUX_SLL2
    case DLT_LINUX_SLL2:
        offset     = 20;
        typeOffset = 0;
        break;
#endif
    case DLT_NULL:
    case DLT_LOOP:
    case DLT_RAW:
    case DLT_IPV4:
    case DLT_IPV6: {
        const auto headerSize = linkType == DLT_NULL || linkType == DLT_LOOP ? 4u : 0u;
        if (bytes.size() <= headerSize) {
            return std::nullopt;
        }
        const auto version = static_cast<std::uint8_t>(bytes[headerSize] >> 4);
        if ((version != 4 && version != 6) || (linkType == DLT_IPV4 && version != 4) ||
            (linkType == DLT_IPV6 && version != 6)) {
            return std::nullopt;
        }
        if (headerSize != 0) {
            auto family = XOS::Common::ReadBigEndian<std::uint32_t>(bytes).value();
            if (linkType == DLT_NULL && family > 255) {
                family = XOS::Common::ReadLittleEndian<std::uint32_t>(bytes).value();
            }
            if ((version == 4 && family != 2) ||
                (version == 6 && family != 10 && family != 24 && family != 28 && family != 30)) {
                return std::nullopt;
            }
        }
        return PacketDecoder::DecodeIp(bytes.subspan(headerSize));
    }
    default: return std::nullopt;
    }

    return Detail::DecodeLinkPayload(bytes, offset, typeOffset);
}

/**
 * @brief Convert the capture timestamp without overflowing the public duration.
 * @param time Capture timestamp from libpcap in seconds and microseconds.
 * @return Microseconds since the Unix epoch, clamped when outside the representable range.
 */
std::chrono::microseconds Timestamp(const timeval& time) {
    using namespace std::chrono;
    constexpr auto factor   = 1'000'000;
    const auto     fraction = std::clamp<std::int64_t>(time.tv_usec, 0, factor - 1);
    if (time.tv_sec > (microseconds::max().count() - fraction) / factor) {
        return microseconds::max();
    }
    if (time.tv_sec < microseconds::min().count() / factor) {
        return microseconds::min();
    }
    return microseconds{static_cast<std::int64_t>(time.tv_sec) * factor + fraction};
}

}  // namespace

/**
 * @brief Owns the libpcap handle, source mode and link type.
 */
struct PacketSniffer::Impl {
    /**
     * @brief Validate the link layer and retain the capture handle.
     * @param handle Open capture to take ownership of.
     * @param live Whether this capture reads from an interface.
     * @throws Error If the capture link type is unsupported.
     */
    Impl(Handle handle, bool live)
        : handle_(std::move(handle)), link_type_(pcap_datalink(handle_.get())), live_(live) {
        if (!SupportsLink(link_type_)) {
            throw Error(
                ErrorKind::TRANSPORT,
                "Unsupported capture link type: " + std::to_string(link_type_));
        }
    }

    /** @brief Hold the single reader slot and keep the capture alive until it is released. */
    static auto ClaimReader(std::shared_ptr<Impl> capture) {
        if (capture->reading_.test_and_set(std::memory_order_acquire)) {
            throw Error(ErrorKind::BACKPRESSURE, "Capture already has an active reader");
        }
        return XOS::Common::ScopeExit([capture = std::move(capture)]() noexcept {
            capture->reading_.clear(std::memory_order_release);
        });
    }

    /**
     * @brief Decode up to one batch of records without blocking a live capture.
     * @return Next decoded packet, or an empty result if the batch had none.
     */
    std::optional<CapturedPacket> ReadBatch() {
        for (int scanned = 0; scanned < 64 && !eof_; ++scanned) {
            pcap_pkthdr*  header = nullptr;
            const u_char* data   = nullptr;
            const auto    result = pcap_next_ex(handle_.get(), &header, &data);
            if (result == PCAP_ERROR_BREAK) {
                eof_ = true;
                return std::nullopt;
            }
            if (result < 0) {
                throw Error(ErrorKind::TRANSPORT, pcap_geterr(handle_.get()));
            }
            if (result == 0) {
                return std::nullopt;
            }
            if (auto payload = Decode(link_type_, {data, header->caplen})) {
                return CapturedPacket{
                    Timestamp(header->ts), header->caplen, header->len, std::move(*payload)};
            }
        }
        return std::nullopt;
    }

    /**
     * @brief Load an offline snapshot during the explicitly synchronous file-open operation.
     * @throws Error If the saved packets exceed the shared memory budget.
     */
    void LoadOffline() {
        while (!eof_) {
            if (auto packet = ReadBatch()) {
                if (!reservation_.TryAdd(sizeof(CapturedPacket))) {
                    throw Error(ErrorKind::BACKPRESSURE, "Offline capture payload budget reached");
                }
                offline_.push_back(std::move(*packet));
            }
        }
        handle_.reset();
    }

    /**
     * @brief Decode a live packet or pop a record from the loaded offline snapshot.
     * @return Packet if one is immediately available.
     */
    std::optional<CapturedPacket> ReadReady() {
        if (live_) {
            return ReadBatch();
        }
        if (offline_.empty()) {
            return std::nullopt;
        }
        auto packet = std::move(offline_.front());
        offline_.pop_front();
        reservation_.Release(sizeof(CapturedPacket));
        return packet;
    }

    /**
     * @brief Read a decoded packet until timeout or cancellation on the caller's thread.
     * @param deadline Absolute read deadline.
     * @param stop Optional cancellation token.
     * @return Next available packet.
     */
    std::optional<CapturedPacket> Read(Clock::time_point deadline, Net::StopToken stop) {
        using namespace std::chrono_literals;
        while (!stop.stop_requested() && Clock::now() < deadline) {
            auto packet = ReadReady();
            if (packet || !live_ || eof_) {
                return packet;
            }
            std::this_thread::sleep_until(std::min(deadline, Clock::now() + 10ms));
        }
        return std::nullopt;
    }

    static Detail::IoTask<std::optional<CapturedPacket>> ReadNext(
        std::shared_ptr<Impl> capture, Clock::time_point deadline, Net::StopToken stop,
        [[maybe_unused]] auto reader) {
        using namespace std::chrono_literals;
        while (!stop.stop_requested() && Clock::now() < deadline) {
            auto packet = capture->ReadReady();
            if (packet || !capture->live_ || capture->eof_) {
                co_return packet;
            }
            co_await Detail::AwaitTime(std::min(deadline, Clock::now() + 10ms));
        }
        co_return std::nullopt;
    }

    /**
     * @brief Poll capture nonblockingly and dispatch bounded batches in packet order.
     * @param capture Owned capture transferred into the asynchronous operation.
     * @param callback Packet handler invoked off the I/O reactor.
     * @param deadline Absolute capture deadline.
     * @param stop Optional cancellation token.
     * @return Suspended capture operation.
     */
    static Detail::IoTask<void> Run(
        std::shared_ptr<Impl> capture,
        Callback              callback,
        Clock::time_point     deadline,
        Net::StopToken       stop) {
        using namespace std::chrono_literals;
        constexpr std::size_t kBatchSize = 32;
        const auto handler = std::make_shared<const Callback>(std::move(callback));
        while (!stop.stop_requested() && Clock::now() < deadline) {
            auto packet = capture->ReadReady();
            if (!packet) {
                if (!capture->live_ || capture->eof_) {
                    break;
                }
                co_await Detail::AwaitTime(std::min(deadline, Clock::now() + 10ms));
                continue;
            }
            std::vector<CapturedPacket> batch;
            batch.reserve(kBatchSize);
            batch.push_back(std::move(*packet));
            while (batch.size() < kBatchSize && !stop.stop_requested() && Clock::now() < deadline) {
                auto next = capture->ReadReady();
                if (!next) {
                    break;
                }
                batch.push_back(std::move(*next));
            }
            auto completion = std::make_shared<std::promise<void>>();
            auto finished   = completion->get_future();
            Net::StopSource done;
            Detail::CallbackPool::Capture().Post(
                [handler, completion, batch = std::move(batch), stop, deadline, done]() mutable {
                    try {
                        for (const auto& packet : batch) {
                            if (stop.stop_requested() || Clock::now() >= deadline) {
                                break;
                            }
                            (*handler)(packet);
                        }
                        completion->set_value();
                    } catch (...) {
                        completion->set_exception(std::current_exception());
                    }
                    done.request_stop();
                });
            co_await Detail::AwaitCallback(done.get_token());
            finished.get();
        }
        co_return std::monostate{};
    }

    /**
     * @brief Capture resource closed on destruction.
     */
    Handle handle_;

    /**
     * @brief Link-layer format selected when opening the source.
     */
    int link_type_;

    /**
     * @brief Whether read deadlines apply to individual reads.
     */
    bool live_;

    /**
     * @brief Retains the sole reader slot across moves and while a callback is active.
     */
    std::atomic_flag reading_{};

    /**
     * @brief Offline data buffered by OpenFile and bookkeeping for capture exhaustion.
     */
    std::deque<CapturedPacket> offline_;
    Detail::PayloadReservation reservation_{Detail::IoPayloadBudget()};
    bool                       eof_ = false;
};

/**
 * @brief Enumerate interface names accepted by Open.
 * @return Interface names supplied by the capture backend.
 * @throws Error If interface enumeration fails.
 */
std::vector<std::string> PacketSniffer::Interfaces() {
    pcap_if_t* list = nullptr;
    char       error[PCAP_ERRBUF_SIZE]{};
    if (pcap_findalldevs(&list, error) != 0) {
        throw Error(ErrorKind::TRANSPORT, error);
    }
    const std::unique_ptr<pcap_if_t, decltype(&pcap_freealldevs)> owned(list, pcap_freealldevs);
    std::vector<std::string>                                      names;
    for (auto* device = list; device != nullptr; device = device->next) {
        names.emplace_back(device->name);
    }
    return names;
}

/**
 * @brief Open a nonblocking live capture without promiscuous mode.
 * @param interfaceName Capture interface identifier from Interfaces.
 * @return Owning live capture.
 * @throws Error If the device cannot be opened or configured.
 * @throws std::invalid_argument If the device name is not usable.
 */
PacketSniffer PacketSniffer::Open(std::string_view interfaceName) {
    if (interfaceName.empty() || interfaceName.find('\0') != std::string_view::npos) {
        throw std::invalid_argument("Invalid capture interface name");
    }
    const std::string name(interfaceName);
    char              error[PCAP_ERRBUF_SIZE]{};
    Handle            handle(pcap_open_live(name.c_str(), 4096, 0, 20, error), pcap_close);
    if (!handle || pcap_setnonblock(handle.get(), 1, error) != 0) {
        throw Error(ErrorKind::TRANSPORT, error);
    }
    return PacketSniffer(std::make_shared<Impl>(std::move(handle), true));
}

/**
 * @brief Open an existing regular capture file.
 * @param path Capture file accepted by libpcap.
 * @return Owning offline capture.
 * @throws Error If the file cannot be opened or its link type is unsupported.
 */
PacketSniffer PacketSniffer::OpenFile(const std::filesystem::path& path) {
    std::error_code status;
    const auto      name = path.string();
    if (name.find('\0') != std::string::npos || !std::filesystem::is_regular_file(path, status)) {
        throw Error(ErrorKind::TRANSPORT, "Capture source is not a readable regular file");
    }
    char   error[PCAP_ERRBUF_SIZE]{};
    Handle handle(pcap_open_offline(name.c_str(), error), pcap_close);
    if (!handle) {
        throw Error(ErrorKind::TRANSPORT, error);
    }
    auto capture = std::make_shared<Impl>(std::move(handle), false);
    capture->LoadOffline();
    return PacketSniffer(std::move(capture));
}

/**
 * @brief Transfer capture ownership.
 * @param other Capture to move from.
 */
PacketSniffer::PacketSniffer(PacketSniffer&& other) noexcept
    : impl_(std::atomic_exchange(&other.impl_, {})) {
}

/**
 * @brief Replace the current capture with a transferred capture.
 * @param other Capture to move from.
 * @return This object.
 */
PacketSniffer& PacketSniffer::operator=(PacketSniffer&& other) noexcept {
    if (this != &other) {
        std::atomic_store(&impl_, std::atomic_exchange(&other.impl_, {}));
    }
    return *this;
}

/**
 * @brief Close the owned capture handle.
 */
PacketSniffer::~PacketSniffer() = default;

/**
 * @brief Read the next decoded observation.
 * @param timeout Positive live read timeout in milliseconds. Ignored for capture files.
 * @param stop Optional cancellation token.
 * @return Observation or an empty result on timeout, cancellation or end of file.
 * @throws Error If a capture read fails.
 */
std::optional<CapturedPacket> PacketSniffer::Next(
    std::chrono::milliseconds timeout,
    Net::StopToken           stop) {
    const auto capture = std::atomic_load(&impl_);
    if (!capture) {
        throw std::logic_error("Capture has been moved");
    }
    const auto reader = Impl::ClaimReader(capture);
    return capture->Read(
        capture->live_ ? Detail::Deadline(timeout) : Clock::time_point::max(), stop);
}

std::future<std::optional<CapturedPacket>> PacketSniffer::NextAsync(
    std::chrono::milliseconds timeout, Net::StopToken stop) {
    auto capture = std::atomic_load(&impl_);
    if (!capture) {
        throw std::logic_error("Capture has been moved");
    }
    const auto deadline = capture->live_ ? Detail::Deadline(timeout) : Clock::time_point::max();
    auto reader = Impl::ClaimReader(capture);
    // Keep the read result consistent with Next: expiry and cancellation return no packet.
    return Impl::ReadNext(std::move(capture), deadline, std::move(stop), std::move(reader)).Start();
}

/**
 * @brief Deliver decoded packets until the capture ends, is stopped or reaches its deadline.
 * @param callback Handler receiving each decoded packet during the call.
 * @param duration Total read window in milliseconds.
 * @param stop Optional cancellation token.
 * @throws Error If a capture read fails.
 */
void PacketSniffer::Capture(
    const Callback&           callback,
    std::chrono::milliseconds duration,
    Net::StopToken           stop) {
    const auto capture = std::atomic_load(&impl_);
    if (!capture) {
        throw std::logic_error("Capture has been moved");
    }
    if (!callback) {
        throw std::invalid_argument("Capture requires a callback");
    }
    const auto reader   = Impl::ClaimReader(capture);
    const auto deadline = Detail::Deadline(duration);
    while (auto packet = capture->Read(deadline, stop)) {
        callback(*packet);
    }
}

/**
 * @brief Transfer capture ownership and deliver observations asynchronously.
 * @param callback Handler invoked on the capture callback pool.
 * @param duration Total read window in milliseconds.
 * @param stop Optional cancellation token.
 * @return Future settled at the end of capture or when the callback or backend throws.
 */
std::future<void> PacketSniffer::CaptureAsync(
    Callback                  callback,
    std::chrono::milliseconds duration,
    Net::StopToken           stop) && {
    auto capture = std::atomic_load(&impl_);
    if (!capture || !callback) {
        throw std::invalid_argument("Capture requires an active source and callback");
    }
    auto       reader   = Impl::ClaimReader(capture);
    const auto deadline = Detail::Deadline(duration);
    auto expected = capture;
    if (!std::atomic_compare_exchange_strong(&impl_, &expected, {})) {
        throw std::logic_error("Capture has been moved");
    }
    // The detached state belongs to the background reader for the rest of its lifetime.
    reader.Release();
    return Impl::Run(std::move(capture), std::move(callback), deadline, stop).Start();
}

/**
 * @brief Take ownership of an initialized capture.
 * @param impl Capture state.
 */
PacketSniffer::PacketSniffer(std::shared_ptr<Impl> impl) noexcept : impl_(std::move(impl)) {
}

}  // namespace Net
