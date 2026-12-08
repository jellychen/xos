/**
 * @file packet-sniffer.cc
 * @brief Decodes ARP and ICMP from native sources and portable capture files.
 */

#include "packet-sniffer.h"
#include "core/completion.h"
#include "file-reader.h"
#include "live-capture.h"
#include "core/callback-pool.h"
#include "core/curl-support.h"
#include "core/io-payload.h"
#include "core/io-task.h"
#include "core/io-wait.h"
#include "core/payload-reservation.h"
#include "common/functional/scope-exit.h"

#include <algorithm>
#include <atomic>
#include <deque>
#include <thread>
#include <utility>

namespace Net {
namespace {

using Clock = std::chrono::steady_clock;

/**
 * @brief Retain an asynchronous capture handler and retire its captures on the Net dispatcher.
 * @param callback Owned handler transferred from the async capture call.
 * @return Shared handler with the dispatcher retaining the final release until it can run.
 * @throws Error If the number of retained capture handlers reaches the admission limit.
 * @throws std::bad_alloc If the handler storage cannot be allocated.
 */
std::shared_ptr<const PacketSniffer::Callback> RetainCaptureHandler(
    PacketSniffer::Callback&& callback) {
    // Keep one reservation through final cleanup so cancellations cannot pile up handlers.
    static constinit Detail::PayloadBudget slots{4096};
    Detail::PayloadReservation             slot(slots);
    if (!slot.TryAdd(1)) {
        throw Error(ErrorKind::BACKPRESSURE, "Capture handler admission limit reached");
    }

    using Handler = std::pair<Detail::PayloadReservation, PacketSniffer::Callback>;
    auto*                    handler = new Handler(std::move(slot), std::move(callback));
    std::shared_ptr<Handler> owner(handler, [](Handler* state) noexcept {
        try {
            Detail::CallbackPool::Capture().Post([state] { delete state; });
        } catch (...) {
            // If dispatch cannot accept cleanup, release ownership on the current thread.
            delete state;
        }
    });
    return std::shared_ptr<const PacketSniffer::Callback>(std::move(owner), &handler->second);
}

/**
 * @brief Arbitrates dispatch and cancellation of one queued capture batch.
 */
class CaptureBatch final {
public:

    /**
     * @brief Retain decoded packets until the batch is delivered or abandoned.
     * @param packets Packet storage moved from the I/O reactor.
     * @param handler Shared application callback for this capture.
     * @throws Error If the shared capture dispatcher has reached its pending batch limit.
     */
    CaptureBatch(
        std::vector<CapturedPacket>&&                         packets,
        const std::shared_ptr<const PacketSniffer::Callback>& handler)
        : packets_(std::move(packets)), handler_(handler), dispatch_slot_(ReserveDispatchSlot()) {
    }

    /**
     * @brief Complete without delivery if the dispatcher has not claimed the batch.
     */
    void CancelQueued() noexcept {
        if (!claimed_.test_and_set(std::memory_order_relaxed)) {
            std::vector<CapturedPacket>{}.swap(packets_);
            handler_.reset();
            done_.request_stop();
        }
    }

    /**
     * @brief Deliver a claimed batch and notify the reactor after the handler returns.
     * @param deadline Last time a packet may be delivered.
     * @param stop Cancellation token checked before every packet.
     */
    void Deliver(Clock::time_point deadline, const StopToken& stop) noexcept {
        if (claimed_.test_and_set(std::memory_order_relaxed)) {
            return;
        }
        try {
            for (const auto& packet : packets_) {
                if (stop.stop_requested() || Clock::now() >= deadline) {
                    break;
                }
                (*handler_)(packet);
            }
        } catch (...) {
            failure_ = std::current_exception();
        }
        done_.request_stop();
    }

    /**
     * @brief Access the completion signal to register a wakeup or observe publication.
     * @return Token signaled after delivery or abandonment.
     */
    [[nodiscard]] StopToken GetCompletion() const noexcept {
        return done_.get_token();
    }

    /**
     * @brief Forward any handler failure once completion has been observed.
     * @pre The completion token has been signaled.
     * @throws Any exception raised by the packet handler.
     */
    void CheckResult() const {
        if (failure_) {
            std::rethrow_exception(failure_);
        }
    }

private:

    /**
     * @brief Bound deferred queue entries even when expired operations have left the reactor.
     * @return Reservation retained through dispatch or abandonment of the queue entry.
     * @throws Error If all pending batch slots are occupied.
     */
    [[nodiscard]] static Detail::PayloadReservation ReserveDispatchSlot() {
        static constinit Detail::PayloadBudget slots{4096};
        Detail::PayloadReservation             reservation(slots);
        if (!reservation.TryAdd(1)) {
            throw Error(ErrorKind::BACKPRESSURE, "Capture callback admission limit reached");
        }
        return reservation;
    }

    /**
     * @brief Packet storage and handler released by the winner of the dispatch claim.
     */
    std::vector<CapturedPacket>                    packets_;
    std::shared_ptr<const PacketSniffer::Callback> handler_;

    /**
     * @brief Counts this batch until its queued invocation has released it.
     */
    Detail::PayloadReservation dispatch_slot_;

    /**
     * @brief Exclusive claim, outcome, and signal that publishes the outcome across threads.
     */
    std::atomic_flag   claimed_{};
    std::exception_ptr failure_;
    StopSource         done_;
};

}  // namespace

/**
 * @brief Owns a live reader or an offline snapshot and serializes reads.
 */
struct PacketSniffer::Impl {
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
     * @brief Reserve memory and append an owned packet to the offline snapshot.
     * @param packet Decoded record to retain until read.
     * @throws Error If the saved packets exceed the shared memory budget.
     */
    void Append(CapturedPacket&& packet) {
        if (!reservation_.TryAdd(sizeof(CapturedPacket))) {
            throw Error(ErrorKind::BACKPRESSURE, "Offline capture payload budget reached");
        }
        offline_.push_back(std::move(packet));
    }

    /**
     * @brief Decode a live packet or pop a record from the loaded offline snapshot.
     * @return Packet if one is immediately available.
     */
    std::optional<CapturedPacket> ReadReady() {
        if (live_) {
            return live_->Read();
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
            if (packet || !live_) {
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
            if (packet || !capture->live_) {
                co_return packet;
            }
            co_await Detail::AwaitTime(std::min(deadline, Clock::now() + 10ms));
        }
        co_return std::nullopt;
    }

    /**
     * @brief Poll capture nonblockingly and dispatch bounded batches in packet order.
     * @param capture Owned capture transferred into the asynchronous operation.
     * @param handler Shared packet handler invoked and released off the I/O reactor.
     * @param deadline Absolute capture deadline.
     * @param stop Optional cancellation token.
     * @return Suspended capture operation.
     */
    static Detail::IoTask<void> Run(
        std::shared_ptr<Impl>           capture,
        std::shared_ptr<const Callback> handler,
        Clock::time_point               deadline,
        Net::StopToken                  stop) {
        using namespace std::chrono_literals;
        constexpr std::size_t kBatchSize = 32;
        while (!stop.stop_requested() && Clock::now() < deadline) {
            auto packet = capture->ReadReady();
            if (!packet) {
                if (!capture->live_) {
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
            const auto delivery = std::make_shared<CaptureBatch>(std::move(batch), handler);
            const auto done     = delivery->GetCompletion();
            const auto cancel   = [&delivery]() noexcept { delivery->CancelQueued(); };
            std::optional<StopCallback<decltype(cancel)>> registration;
            if (stop.stop_possible()) {
                registration.emplace(stop, cancel);
            }
            if (!done.stop_requested()) {
                Detail::CallbackPool::Capture().Post(
                    [delivery, stop, deadline] { delivery->Deliver(deadline, stop); });
                co_await Detail::AwaitCallback(done, deadline);
            }
            if (!done.stop_requested()) {
                delivery->CancelQueued();
                if (!done.stop_requested()) {
                    // A running callback still owns its arguments until it returns.
                    co_await Detail::AwaitCallback(done);
                }
            }
            delivery->CheckResult();
        }
        co_return std::monostate{};
    }

    /**
     * @brief Native source, present only for live captures.
     */
    std::unique_ptr<Detail::LiveCapture> live_;

    /**
     * @brief Retains the sole reader slot across moves and while a callback is active.
     */
    std::atomic_flag reading_{};

    /**
     * @brief Offline data buffered by OpenFile.
     */
    std::deque<CapturedPacket> offline_;
    Detail::PayloadReservation reservation_{Detail::IoPayloadBudget()};
};

/**
 * @brief Enumerate interface names accepted by Open.
 * @return Interface names supplied by the capture backend.
 * @throws Error If interface enumeration fails.
 */
std::vector<std::string> PacketSniffer::Interfaces() {
    return Detail::ListCaptureInterfaces();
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
    auto capture = std::make_shared<Impl>();
    capture->live_ = Detail::OpenLiveCapture(std::string(interfaceName));
    return PacketSniffer(std::move(capture));
}

/**
 * @brief Open an existing regular capture file.
 * @param path Regular PCAP or PCAPNG file.
 * @return Owning offline capture.
 * @throws Error If the file cannot be opened or its link type is unsupported.
 */
PacketSniffer PacketSniffer::OpenFile(const std::filesystem::path& path) {
    auto capture = std::make_shared<Impl>();
    Detail::ReadCaptureFile(path, [&capture](CapturedPacket&& packet) {
        capture->Append(std::move(packet));
    });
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

/**
 * @brief Read a saved observation immediately or schedule a nonblocking live read.
 * @param timeout Positive live read deadline in milliseconds, ignored for offline sources.
 * @param stop Optional cancellation token.
 * @return Future for an observation, or an empty result on cancellation, timeout or EOF.
 * @throws Error If the source is busy or a live read cannot be admitted.
 * @throws std::logic_error If the capture has been moved.
 * @throws std::invalid_argument If the live timeout is invalid.
 */
std::future<std::optional<CapturedPacket>> PacketSniffer::NextAsync(
    std::chrono::milliseconds timeout,
    Net::StopToken            stop) {
    return Detail::SubmitFuture<std::optional<CapturedPacket>>([&](auto completion) {
        StartNext(timeout, stop, std::move(completion));
    });
}

/**
 * @brief Submit the operation and dispatch its result on the shared Net callback thread.
 * @param onComplete Owned callback for the completed outcome.
 * @param timeout Positive live read deadline in milliseconds, ignored for offline sources.
 * @param stop Optional token to stop waiting or searching for a packet.
 * @return Future for callback dispatch.
 */
std::future<void> PacketSniffer::NextWithCallback(
    AsyncCallback<std::optional<CapturedPacket>> onComplete,
    std::chrono::milliseconds timeout,
    Net::StopToken stop) {
    return Detail::SubmitCallback<std::optional<CapturedPacket>>(std::move(onComplete), [&](auto completion) {
        StartNext(timeout, stop, std::move(completion));
    });
}

/**
 * @brief Submit with the selected completion.
 * @param timeout Positive live read deadline in milliseconds, ignored for offline sources.
 * @param stop Optional token to stop waiting or searching for a packet.
 * @param completion Owned result endpoint.
 */
void PacketSniffer::StartNext(
    std::chrono::milliseconds timeout,
    Net::StopToken stop,
    Detail::Completion<std::optional<CapturedPacket>> completion) {
    auto capture = std::atomic_load(&impl_);
    if (!capture) {
        throw std::logic_error("Capture has been moved");
    }
    const auto deadline  = capture->live_ ? Detail::Deadline(timeout) : Clock::time_point::max();
    auto       reader    = Impl::ClaimReader(capture);
    const bool cancelled = stop.stop_requested();
    if (cancelled || !capture->live_) {
        // Offline snapshots are already in memory, so they can complete without a reactor slot.
        auto packet = cancelled ? std::nullopt : capture->ReadReady();
        capture->reading_.clear(std::memory_order_release);
        reader.Release();
        completion.set_value(std::move(packet));
        return;
    }
    // Keep the read result consistent with Next: expiry and cancellation return no packet.
    Impl::ReadNext(std::move(capture), deadline, std::move(stop), std::move(reader)).Start(std::move(completion));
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
 * @param callback Handler invoked and retired on the shared Net callback thread.
 * @param duration Total read window in milliseconds.
 * @param stop Optional cancellation token.
 * @return Future settled at the end of capture or when the callback or backend throws.
 * @throws Error If the capture cannot be admitted. A rejected submission leaves the original
 * source available for retry unless it has already been replaced by another move.
 */
std::future<void> PacketSniffer::CaptureAsync(
    Callback                  callback,
    std::chrono::milliseconds duration,
    Net::StopToken            stop) && {
    return Detail::SubmitFuture<void>([&](auto completion) {
        std::move(*this).StartCapture(std::move(callback), duration, stop, std::move(completion));
    });
}

/**
 * @brief Submit the operation and dispatch its result on the shared Net callback thread.
 * @param callback Handler invoked with a packet borrowed until the handler returns.
 * @param duration Positive read window in milliseconds.
 * @param onComplete Owned callback for the completed outcome.
 * @param stop Optional token to stop reading early.
 * @return Future for callback dispatch.
 */
std::future<void> PacketSniffer::CaptureWithCallback(
    Callback callback,
    std::chrono::milliseconds duration,
    AsyncCallback<void> onComplete,
    Net::StopToken stop) && {
    return Detail::SubmitCallback<void>(std::move(onComplete), [&](auto completion) {
        std::move(*this).StartCapture(std::move(callback), duration, stop, std::move(completion));
    });
}

/**
 * @brief Submit with the selected completion.
 * @param callback Handler invoked with a packet borrowed until the handler returns.
 * @param duration Positive read window in milliseconds.
 * @param stop Optional token to stop reading early.
 * @param completion Owned result endpoint.
 */
void PacketSniffer::StartCapture(
    Callback callback,
    std::chrono::milliseconds duration,
    Net::StopToken stop,
    Detail::Completion<void> completion) && {
    auto capture = std::atomic_load(&impl_);
    if (!capture || !callback) {
        throw std::invalid_argument("Capture requires an active source and callback");
    }
    auto       reader   = Impl::ClaimReader(capture);
    const auto deadline = Detail::Deadline(duration);
    auto       handler  = RetainCaptureHandler(std::move(callback));
    auto       expected = capture;
    if (!std::atomic_compare_exchange_strong(&impl_, &expected, {})) {
        throw std::logic_error("Capture has been moved");
    }
    try {
        // Hold the source and handler until admission either succeeds or can be rolled back.
        Impl::Run(capture, handler, deadline, stop).Start(std::move(completion));
        reader.Release();
    } catch (...) {
        // Preserve any replacement installed while the detached submission was being attempted.
        std::shared_ptr<Impl> empty;
        std::atomic_compare_exchange_strong(&impl_, &empty, capture);
        throw;
    }
}

/**
 * @brief Take ownership of an initialized capture.
 * @param impl Capture state.
 */
PacketSniffer::PacketSniffer(std::shared_ptr<Impl> impl) noexcept : impl_(std::move(impl)) {
}

}  // namespace Net
