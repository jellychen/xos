/**
 * @file lanhello.cc
 * @brief Publication lifecycle, bounded discovery and peer deduplication.
 */

#include "lanhello.h"
#include "dns-wire.h"
#include "transport.h"
#include <common/strings/utf8.h>
#include <common/uuid/uuid.h>

#include <algorithm>
#include <atomic>
#include <exception>
#include <map>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <thread>
#include <utility>

namespace XOS::LanHello {
namespace {

using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;
using Detail::Interface;
using Detail::Transport;

/**
 * @brief Wake interval for cancellation, interface retry interval, and publication refresh.
 */
constexpr auto kPollSlice           = 100ms;
constexpr auto kNetworkRefresh      = 2s;
constexpr auto kAnnouncementRefresh = 60s;

/**
 * @brief Construct a publication identity after validating caller-owned data.
 * @param name UTF-8 display name.
 * @param port Nonzero TCP application port.
 * @return Owned device description with a unique DNS-SD instance.
 * @throws std::invalid_argument If the name or port cannot be advertised.
 * @throws std::system_error If the system random source fails.
 */
Device MakeDevice(std::string_view name, std::uint16_t port) {
    if (port == 0 || name.empty() || name.size() > 63 || name.find('\0') != name.npos ||
        !Common::IsValidUtf8(name)) {
        throw std::invalid_argument("LanHello: expected a 1–63 byte UTF-8 name and nonzero port");
    }
    const auto id = Common::UUID::GenerateRandomV4();
    if (!id) {
        throw std::system_error(id.GetError(), "LanHello: generate advertisement identity");
    }
    return {id.GetValue().AsLowercaseString(), std::string(name), port, {}};
}

/**
 * @brief Send a query or advertisement on each active link.
 * @param sockets Joined transports.
 * @param query Encoded browse question. Ignored when sending an advertisement.
 * @param device Optional publication record. Null sends a browse question.
 * @param goodbye True to withdraw an advertisement.
 * @return Error if every link failed, otherwise zero.
 */
std::error_code SendOnLinks(
    const std::vector<Transport>& sockets,
    std::string_view              query,
    const Device*                 device  = nullptr,
    bool                          goodbye = false) {
    std::error_code error = std::make_error_code(std::errc::network_unreachable);
    bool            sent  = false;
    for (const auto& socket : sockets) {
        for (const auto& link : socket.Interfaces()) {
            const auto status = device
                                    ? socket.Send(link, Detail::MakeAnswer(*device, link, goodbye))
                                    : socket.Send(link, query);
            if (status) {
                error = status;
            } else {
                sent = true;
            }
        }
    }
    return sent ? std::error_code{} : error;
}

/**
 * @brief Merge an endpoint into the scan snapshot or withdraw its announced addresses.
 * @param devices Results keyed by case-folded DNS-SD instance ID.
 * @param incoming Device or goodbye received on one link.
 */
void UpdateDevice(std::map<std::string, Device, std::less<>>& devices, Device&& incoming) {
    auto position = devices.find(incoming.id_);
    if (incoming.port_ == 0) {
        if (position != devices.end()) {
            auto& addresses = position->second.addresses_;
            std::erase_if(addresses, [&](const std::string& address) {
                return std::find(incoming.addresses_.begin(), incoming.addresses_.end(), address) !=
                       incoming.addresses_.end();
            });
            if (addresses.empty()) {
                devices.erase(position);
            }
        }
        return;
    }
    if (position == devices.end()) {
        auto id = incoming.id_;
        devices.emplace(std::move(id), std::move(incoming));
        return;
    }

    auto& peer = position->second;
    if (peer.port_ != incoming.port_) {
        // A changed service port invalidates the combination of old addresses and port.
        peer = std::move(incoming);
        return;
    }
    peer.name_ = std::move(incoming.name_);
    for (auto& address : incoming.addresses_) {
        if (std::find(peer.addresses_.begin(), peer.addresses_.end(), address) ==
            peer.addresses_.end()) {
            peer.addresses_.push_back(std::move(address));
        }
    }
}

}  // namespace

/**
 * @brief Owns the immutable advertisement and serializes its recoverable status.
 */
struct Advertiser::State {
    /**
     * @brief Device description shared read-only between the caller and worker.
     */
    Device device_;

    /**
     * @brief Guards the current background error.
     */
    mutable std::mutex mutex_;

    /**
     * @brief Last publication error. Cleared once a send succeeds.
     */
    std::error_code error_;

    /**
     * @brief Stop request set by the advertiser destructor.
     */
    std::atomic<bool> stopping_ = false;

    /**
     * @brief Joined before the advertiser releases its shared state.
     */
    std::thread worker_;

    /**
     * @brief Publish a recoverable or terminal error to the caller.
     * @param status Current error, or zero when publication resumes.
     */
    void SetError(std::error_code status) {
        std::lock_guard lock(mutex_);
        error_ = status;
    }

    /**
     * @brief Answer queries and refresh memberships after network changes.
     * @param interfaces Startup interface inventory.
     * @param sockets Startup multicast memberships.
     */
    void Run(std::vector<Interface>&& interfaces, std::vector<Transport>&& sockets) {
        auto refresh  = Clock::now() + kNetworkRefresh;
        auto announce = Clock::now() + 1s;

        // Jitter each instance's reply and coalesce repeats from several links or browsers.
        const auto jitter = 20ms + std::chrono::milliseconds(
                                       (static_cast<unsigned char>(device_.id_[0]) * 17 +
                                        static_cast<unsigned char>(device_.id_[1])) %
                                       81);
        std::optional<Clock::time_point>                      reply;
        const std::function<void(std::string_view, unsigned)> receive = [&](std::string_view wire,
                                                                            unsigned) {
            if (!reply && Detail::WantsAnswer(wire, device_)) {
                reply = Clock::now() + jitter;
            }
        };
        while (!stopping_.load(std::memory_order_relaxed)) {
            const auto now = Clock::now();
            try {
                if (now >= refresh) {
                    refresh      = now + kNetworkRefresh;
                    auto updated = Detail::GetInterfaces();
                    if (sockets.empty() || !Detail::SameInterfaces(interfaces, updated)) {
                        auto replacement = Transport::Open(updated);
                        if (!sockets.empty()) {
                            static_cast<void>(SendOnLinks(sockets, {}, &device_, true));
                        }
                        sockets    = std::move(replacement);
                        interfaces = std::move(updated);
                        announce   = now;
                    }
                }
                if (sockets.empty()) {
                    // Winsock does not accept polling an empty set. Await the next rejoin attempt.
                    std::this_thread::sleep_for(kPollSlice);
                    continue;
                }
                if (now >= announce || (reply && now >= *reply)) {
                    reply.reset();
                    if (const auto error = SendOnLinks(sockets, {}, &device_)) {
                        throw std::system_error(error, "LanHello: send announcement");
                    }
                    SetError({});
                    announce = now + kAnnouncementRefresh;
                }
                const auto wake = std::min({refresh, announce, reply.value_or(announce)});
                const auto delay =
                    std::chrono::ceil<std::chrono::milliseconds>(wake - Clock::now());
                Transport::Receive(
                    sockets,
                    std::clamp(delay, std::chrono::milliseconds::zero(), kPollSlice),
                    receive);
            } catch (const std::system_error& failure) {
                SetError(failure.code());
                sockets.clear();
                reply.reset();
                refresh = Clock::now() + kNetworkRefresh;
            }
        }

        if (!sockets.empty()) {
            static_cast<void>(SendOnLinks(sockets, {}, &device_, true));
        }
    }
};

/**
 * @brief Start the publication worker and wait for its initial send status.
 * @param name User-facing UTF-8 device name.
 * @param port TCP port advertised for this device.
 * @throws std::invalid_argument If the name or port is not valid.
 * @throws std::system_error If identity generation, transport setup or worker startup fails.
 */
Advertiser::Advertiser(std::string_view name, std::uint16_t port) : Advertiser(name, port, false) {
}

/**
 * @brief Launch publication and apply the selected initial network error handling.
 * @param name User-facing UTF-8 device name.
 * @param port TCP application port.
 * @param retryNetwork Whether to recover from a startup network error in the background.
 * @throws std::invalid_argument If the name or port is invalid.
 * @throws std::system_error If a required startup operation fails.
 */
Advertiser::Advertiser(std::string_view name, std::uint16_t port, bool retryNetwork)
    : state_(std::make_unique<State>()) {
    state_->device_ = MakeDevice(name, port);
    std::promise<void> startup;
    auto               ready = startup.get_future();
    state_->worker_ =
        std::thread([state = state_.get(), retryNetwork, startup = std::move(startup)]() mutable {
            std::vector<Interface> interfaces;
            std::vector<Transport> sockets;
            try {
                try {
                    interfaces = Detail::GetInterfaces();
                    sockets    = Transport::Open(interfaces);
                    if (const auto error = SendOnLinks(sockets, {}, &state->device_)) {
                        throw std::system_error(error, "LanHello: send startup announcement");
                    }
                } catch (const std::system_error& failure) {
                    if (!retryNetwork) {
                        throw;
                    }
                    state->SetError(failure.code());
                    sockets.clear();
                }
                startup.set_value();
            } catch (...) {
                startup.set_exception(std::current_exception());
                return;
            }

            try {
                state->Run(std::move(interfaces), std::move(sockets));
            } catch (const std::bad_alloc&) {
                state->SetError(std::make_error_code(std::errc::not_enough_memory));
            } catch (...) {
                state->SetError(std::make_error_code(std::errc::io_error));
            }
        });
    try {
        ready.get();
    } catch (...) {
        // A failed constructor does not run the advertiser destructor.
        state_->worker_.join();
        throw;
    }
}

/**
 * @brief Request worker shutdown and wait for its goodbye and socket cleanup.
 */
Advertiser::~Advertiser() {
    state_->stopping_.store(true, std::memory_order_relaxed);
    state_->worker_.join();
}

/**
 * @brief Borrow the immutable instance identifier.
 * @return DNS-SD identifier owned by the advertiser.
 */
std::string_view Advertiser::Id() const noexcept {
    return state_->device_.id_;
}

/**
 * @brief Read the most recent worker failure safely across threads.
 * @return Zero if publication is healthy, or the operation's error code.
 */
std::error_code Advertiser::Error() const {
    std::lock_guard lock(state_->mutex_);
    return state_->error_;
}

/**
 * @brief Collect devices during a bounded scan and merge duplicate responses.
 * @param timeout Maximum scan duration after entry.
 * @param excludeId Instance to omit, or empty to include every instance.
 * @param cancellation Optional cancellation object.
 * @return Snapshot of devices and their discovered addresses in identifier order.
 * @throws std::invalid_argument If timeout is negative.
 * @throws std::system_error If discovery transport operations fail.
 */
std::vector<Device> Discover(
    std::chrono::milliseconds timeout,
    std::string_view          excludeId,
    const Cancellation*       cancellation) {
    if (timeout < 0ms) {
        throw std::invalid_argument("LanHello: discovery timeout cannot be negative");
    }
    if (timeout == 0ms || (cancellation && cancellation->IsCanceled())) {
        return {};
    }
    const auto start     = Clock::now();
    const auto remaining = [&] {
        return timeout -
               std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start);
    };
    const auto                                            query = Detail::MakeQuery();
    std::vector<Interface>                                interfaces;
    std::vector<Transport>                                sockets;
    std::map<std::string, Device, std::less<>>            devices;
    const std::function<void(std::string_view, unsigned)> receive = [&](std::string_view wire,
                                                                        unsigned         scope) {
        for (auto& device : Detail::ReadAnswer(wire, scope)) {
            if (device.id_ != excludeId) {
                UpdateDevice(devices, std::move(device));
            }
        }
    };

    auto               nextQuery = start;
    auto               refresh   = start;
    auto               spacing   = 1s;
    std::exception_ptr networkError;
    while (!cancellation || !cancellation->IsCanceled()) {
        const auto timeLeft = remaining();
        if (timeLeft <= 0ms) {
            break;
        }
        const auto now = Clock::now();
        try {
            if (now >= refresh) {
                refresh            = now + kNetworkRefresh;
                auto       updated = Detail::GetInterfaces();
                const bool changed = !Detail::SameInterfaces(interfaces, updated);
                if (sockets.empty() || changed) {
                    sockets    = Transport::Open(updated);
                    interfaces = std::move(updated);
                    nextQuery  = now;
                    spacing    = 1s;
                    if (changed) {
                        // Addresses scoped to the old interface inventory may no longer be usable.
                        devices.clear();
                    }
                }
            }
            // Recheck the deadline after interface enumeration and socket setup.
            if (remaining() <= 0ms || (cancellation && cancellation->IsCanceled())) {
                break;
            }
            if (sockets.empty()) {
                std::this_thread::sleep_for(std::min(remaining(), kPollSlice));
                continue;
            }
            if (now >= nextQuery) {
                if (const auto error = SendOnLinks(sockets, query)) {
                    throw std::system_error(error, "LanHello: send discovery query");
                }
                networkError = nullptr;
                nextQuery    = now + spacing;
                spacing      = std::min(spacing * 2, 60s);
            }
            const auto wake = std::min(nextQuery, refresh);
            const auto untilWork =
                std::chrono::ceil<std::chrono::milliseconds>(wake - Clock::now());
            Transport::Receive(
                sockets, std::max(0ms, std::min({remaining(), kPollSlice, untilWork})), receive);
        } catch (const std::system_error& failure) {
            // An unavailable multicast capability cannot recover during this scan.
            if (failure.code() == std::errc::operation_not_supported) {
                throw;
            }
            // Keep the original platform error available while retrying inside the scan window.
            networkError = std::current_exception();
            sockets.clear();
            refresh = Clock::now() + 250ms;
        }
    }
    if (networkError && (!cancellation || !cancellation->IsCanceled())) {
        std::rethrow_exception(networkError);
    }
    std::vector<Device> result;
    result.reserve(devices.size());
    for (auto& [id, device] : devices) {
        std::sort(device.addresses_.begin(), device.addresses_.end());
        result.push_back(std::move(device));
    }
    return result;
}

/**
 * @brief Start an owned worker and propagate the scan outcome through a future.
 * @param timeout Maximum scan duration.
 * @param excludeId Identifier to copy into the worker.
 * @param cancellation Optional cancellation object.
 * @return Future with devices or a worker exception.
 * @throws std::system_error If asynchronous launch fails.
 */
std::future<std::vector<Device>> DiscoverAsync(
    std::chrono::milliseconds timeout,
    std::string_view          excludeId,
    const Cancellation*       cancellation) {
    const auto cancel = cancellation ? std::optional(*cancellation) : std::nullopt;
    return std::async(std::launch::async, [timeout, id = std::string(excludeId), cancel] {
        return Discover(timeout, id, cancel ? &*cancel : nullptr);
    });
}

}  // namespace XOS::LanHello
