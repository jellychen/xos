/**
 * @file client.cc
 * @brief Runs bounded SSDP searches on Net's shared nonblocking reactor.
 */

#include "client.h"
#include "message.h"
#include "core/callback-pool.h"
#include "core/datagram.h"
#include "core/error.h"
#include "core/io-payload.h"
#include "core/io-task.h"
#include "core/io-wait.h"
#include "core/payload-reservation.h"

#include <algorithm>
#include <array>
#include <memory>
#include <utility>

namespace Net {
namespace {

using Clock   = std::chrono::steady_clock;
using Devices = SsdpClient::Devices;
using namespace std::chrono_literals;

/**
 * @brief Validate the search before admitting work and calculate its absolute deadline.
 * @param options Destination, target and resource limits supplied by the caller.
 * @return Monotonic end of the search window.
 * @throws std::invalid_argument If a limit, search target, or route combination is invalid.
 */
Clock::time_point CheckOptions(const SsdpOptions& options) {
    if (options.timeout_ < 1ms || options.timeout_ > 60s || options.max_results_ == 0 ||
        options.max_results_ > 128 || options.port_ == 0 || options.search_target_.empty() ||
        options.search_target_.size() > 512 || options.address_.size() > 64 ||
        options.ipv4_interface_.size() > 15 ||
        std::any_of(
            options.search_target_.begin(), options.search_target_.end(), [](unsigned char byte) {
                return byte <= 32 || byte >= 127;
            })) {
        throw std::invalid_argument("Invalid SSDP search options");
    }
    if ((!options.address_.empty() || options.ipv6_interface_ != 0) &&
        !options.ipv4_interface_.empty()) {
        throw std::invalid_argument(
            "An IPv4 multicast interface requires an IPv4 multicast search");
    }
    if (!options.address_.empty() && options.ipv6_interface_ != 0) {
        throw std::invalid_argument("An IPv6 interface index requires an IPv6 multicast search");
    }
    return Detail::Deadline(options.timeout_);
}

/**
 * @brief Serialize one SSDP search into a single datagram.
 * @param address Numeric destination used in the Host header.
 * @param options Validated search target, port and time budget.
 * @param multicast Whether the request needs an MX response window.
 * @return Owned request bytes ready for UDP transmission.
 */
std::string MakeRequest(std::string_view address, const SsdpOptions& options, bool multicast) {
    const bool  ipv6    = address.find(':') != address.npos;
    std::string request = "M-SEARCH * HTTP/1.1\r\nHOST: ";
    if (ipv6) {
        request.push_back('[');
    }
    request.append(address);
    if (ipv6) {
        request.push_back(']');
    }
    request += ":" + std::to_string(options.port_) + "\r\nMAN: \"ssdp:discover\"\r\n";
    if (multicast) {
        const auto seconds =
            std::min(5s, std::chrono::ceil<std::chrono::seconds>(options.timeout_));
        request += "MX: " + std::to_string(seconds.count()) + "\r\n";
    }
    request += "ST: " + options.search_target_ + "\r\n\r\n";
    return request;
}

/**
 * @brief Send a search and collect valid, distinct replies until its deadline.
 * @param options Validated, owned discovery settings.
 * @param deadline Monotonic end of the caller's search window.
 * @return Task returning the collected devices in reply order.
 */
Detail::IoTask<Devices> Search(SsdpOptions options, Clock::time_point deadline) {
    Devices results;
    if (Clock::now() >= deadline) {
        co_return results;
    }

    const bool                      multicast = options.address_.empty();
    const std::string_view          address   = !multicast ? std::string_view(options.address_)
                                                : options.ipv6_interface_ != 0 ? "ff02::c"
                                                                               : "239.255.255.250";
    const Detail::DatagramMulticast route{options.ipv4_interface_, options.ipv6_interface_};
    Detail::Datagram socket(address, options.port_, 0, false, multicast ? &route : nullptr);
    const auto       request = MakeRequest(address, options, multicast);
    while (Clock::now() < deadline) {
        if (socket.TrySend(request)) {
            break;
        }
        co_await Detail::AwaitSocket(socket.Handle(), CURL_WAIT_POLLOUT, deadline);
    }

    Detail::PayloadReservation payload(Detail::IoPayloadBudget());
    while (Clock::now() < deadline) {
        // Yield after a bounded batch so noisy links cannot monopolize an I/O worker.
        for (unsigned scanned = 0; scanned < 32 && Clock::now() < deadline; ++scanned) {
            std::array<char, Detail::kMaxSsdpReply> wire;
            const auto                              datagram = socket.TryReceive(wire);
            if (!datagram) {
                break;
            }
            auto device = Detail::ParseSsdpReply(*datagram, options.search_target_);
            if (!device || std::any_of(results.begin(), results.end(), [&](const auto& existing) {
                    return existing.usn_ == device->usn_ &&
                           existing.search_target_ == device->search_target_ &&
                           existing.location_ == device->location_;
                })) {
                continue;
            }
            if (!payload.TryAdd(sizeof(SsdpDevice) + datagram->size())) {
                throw Error(ErrorKind::BACKPRESSURE, "SSDP response payload budget reached");
            }
            results.push_back(std::move(*device));
            if (results.size() == options.max_results_) {
                co_return results;
            }
        }
        co_await Detail::AwaitSocket(socket.Handle(), CURL_WAIT_POLLIN, deadline);
    }
    co_return results;
}

/**
 * @brief Owns a reserved callback slot until the discovery result is delivered.
 */
struct Delivery {
    /**
     * @brief Application callback, acknowledgement and conservative payload reservation.
     */
    SsdpClient::Callback       callback_;
    std::promise<void>         completion_;
    Detail::PayloadReservation reservation_;
};

}  // namespace

/**
 * @brief Wait synchronously for a discovery submitted to the I/O reactor.
 * @param options Owned destination and bounds.
 * @param stop Optional cancellation token.
 * @return Matching advertisements, possibly empty.
 */
SsdpClient::Devices SsdpClient::Discover(SsdpOptions options, StopToken stop) {
    return DiscoverAsync(std::move(options), std::move(stop)).get();
}

/**
 * @brief Submit discovery and return its asynchronous result.
 * @param options Owned destination and bounds.
 * @param stop Optional cancellation token.
 * @return Future that holds matching advertisements.
 */
std::future<SsdpClient::Devices> SsdpClient::DiscoverAsync(SsdpOptions options, StopToken stop) {
    const auto deadline = CheckOptions(options);
    return Search(std::move(options), deadline).Start(Clock::time_point::max(), std::move(stop));
}

/**
 * @brief Dispatch discovery results, including early cancellation, on the Net callback thread.
 * @param callback Application result handler.
 * @param options Owned destination and bounds.
 * @param stop Optional cancellation token.
 * @return Future acknowledging delivery or reporting dispatch and callback errors.
 */
std::future<void>
SsdpClient::DiscoverAsync(Callback callback, SsdpOptions options, StopToken stop) {
    if (!callback) {
        throw std::invalid_argument("SSDP discovery requires a completion callback");
    }
    const auto deadline    = CheckOptions(options);
    auto&      dispatcher  = Detail::CallbackPool::Ssdp();
    auto       reservation = dispatcher.MakePayloadReservation();
    const auto reserve =
        sizeof(Delivery) + options.max_results_ * (sizeof(SsdpDevice) + Detail::kMaxSsdpReply);
    if (!reservation.TryAdd(reserve)) {
        throw Error(ErrorKind::BACKPRESSURE, "SSDP callback payload budget reached");
    }
    const auto delivery =
        std::make_shared<Delivery>(Delivery{std::move(callback), {}, std::move(reservation)});
    auto  completed = delivery->completion_.get_future();
    auto* queue     = &dispatcher;
    Search(std::move(options), deadline)
        .StartWithHandler(
            [delivery, queue](std::optional<Devices> devices, std::exception_ptr failure) {
                try {
                    queue->Post([delivery, devices = std::move(devices), failure]() mutable {
                        std::exception_ptr callbackFailure;
                        try {
                            delivery->callback_(devices ? std::move(*devices) : Devices{}, failure);
                        } catch (...) {
                            callbackFailure = std::current_exception();
                        }
                        delivery->callback_ = {};
                        delivery->reservation_.Reset();
                        if (callbackFailure) {
                            delivery->completion_.set_exception(std::move(callbackFailure));
                        } else {
                            delivery->completion_.set_value();
                        }
                    });
                } catch (...) {
                    delivery->completion_.set_exception(std::current_exception());
                }
            },
            std::move(stop));
    return completed;
}

/**
 * @brief Dispatch an SSDP result through the common operation completion endpoint.
 * @param callback Owned completion handler.
 * @param options Destination and search limits.
 * @param stop Optional cancellation token.
 * @return Future for callback dispatch.
 */
std::future<void> SsdpClient::DiscoverWithCallback(
    AsyncCallback<Devices> callback, SsdpOptions options, StopToken stop) {
    return Detail::SubmitCallback<Devices>(std::move(callback), [&](auto completion) {
        const auto deadline = CheckOptions(options);
        Search(std::move(options), deadline)
            .Start(std::move(completion), Clock::time_point::max(), std::move(stop));
    });
}

}  // namespace Net
