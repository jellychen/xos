/**
 * @file link-probe-tests.cc
 * @brief Verifies diagnostic entry points and results using local sockets.
 */

#include <link-probe/link-probe.h>

#include "../../components/link-probe/async-worker.h"
#include "../../components/link-probe/backend/reactor.h"
#include "../../components/link-probe/backend/socket.h"
#if !defined(_WIN32)
#include "../../components/link-probe/backend/posix/icmp.h"
#endif

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <future>
#include <iostream>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace {

using namespace XOS::LinkProbe;
using namespace std::chrono_literals;

/**
 * @brief Report the expectation that failed and terminate the test.
 * @param condition Whether the expectation was met.
 * @param message Explanation printed on failure.
 */
void Require(bool condition, const char* message) {
    if (!condition) {
        std::cerr << message << '\n';
        std::exit(1);
    }
}

/**
 * @brief Test an open and a closed TCP port on the loopback interface.
 * @param family IP version to test.
 * @param requireLoopback Whether missing IPv6 support must fail the test.
 */
void CheckTcpLoopback(AddressFamily family, bool requireLoopback) {
    const bool  ipv6 = family == AddressFamily::IPV6;
    const char* host = ipv6 ? "::1" : "127.0.0.1";
    Options options{.mode_ = Mode::TCP_CONNECT, .family_ = family, .count_ = 1, .timeout_ = 500ms};

    // Let the OS choose the port so tests can run alongside other processes.
    std::optional<Detail::Socket> listener(
        std::in_place, socket(ipv6 ? AF_INET6 : AF_INET, SOCK_STREAM, IPPROTO_TCP));
    if (listener->Get() == Detail::kInvalidSocket && ipv6) {
        std::cout << "IPv6 TCP unavailable (" << Detail::GetSocketError() << ")\n";
        Require(!requireLoopback, "IPv6 TCP loopback is required");
        return;
    }
    Require(listener->Get() != Detail::kInvalidSocket, "Unable to allocate a TCP test socket");

    Detail::Address local;
    Require(Detail::Resolve(host, options, local) == 0, "Loopback address failed to resolve");
    auto* port = ipv6 ? &reinterpret_cast<sockaddr_in6*>(local.Data())->sin6_port
                      : &reinterpret_cast<sockaddr_in*>(local.Data())->sin_port;
    *port      = 0;
    if (bind(listener->Get(), local.Data(), local.size_) != 0) {
        const auto error = Detail::SocketError(Detail::GetSocketError());
        if (ipv6 &&
            (error.status_ == Status::UNREACHABLE || error.status_ == Status::UNSUPPORTED)) {
            std::cout << "IPv6 loopback unavailable (" << error.native_error_ << ")\n";
            Require(!requireLoopback, "IPv6 TCP loopback is required");
            return;
        }
        std::cerr << "Loopback bind failed (" << error.native_error_ << ")\n";
        std::exit(1);
    }
    Require(getsockname(listener->Get(), local.Data(), &local.size_) == 0, "Port lookup failed");
    options.port_ = ntohs(*port);

    Require(listen(listener->Get(), 4) == 0, "Unable to listen on the test socket");
    const auto connected = CheckTcpAsync(std::string(host), options.port_).get();
    if (connected.status_ != Status::REACHED) {
        std::cerr << "TCP handshake failed on " << host << " (status "
                  << static_cast<int>(connected.status_) << ", native " << connected.native_error_
                  << ")\n";
        std::exit(1);
    }
    Require(connected.destination_ == host, "Unexpected TCP destination");
    Require(
        connected.hops_.size() == 1 && connected.hops_[0].GetStatistics().received_ == 1,
        "TCP success must record the handshake timing");
    const auto named = RunAsync("localhost", options).get();
    Require(
        named.IsSuccessful() && named.destination_ == host,
        "A resolved hostname did not hand off to the TCP event loop");

    // Close the listener before testing the same port on stacks that wait for bound sockets.
    listener.reset();
#if defined(_WIN32)
    // Windows may retry a refused SYN past the default one-second diagnostic deadline.
    options.timeout_ = 5s;
    const auto refused = Run(host, options);
#else
    const auto refused = CheckTcp(host, options.port_);
#endif
    if (refused.status_ != Status::REFUSED) {
        std::cerr << "Expected " << host << " to refuse a connection to the closed port (status "
                  << static_cast<int>(refused.status_) << ", native " << refused.native_error_
                  << ")\n";
        std::exit(1);
    }
    Require(
        refused.hops_.size() == 1 && refused.hops_[0].samples_[0].rtt_.has_value(),
        "TCP refusal must record the response and timing");
}

/**
 * @brief Verify ICMP sample collection and asynchronous ownership for one IP family.
 * @param host Numeric loopback address.
 * @param family IP version to use.
 * @param requireLoopback Whether missing ICMP support must fail the test.
 */
void CheckIcmp(const char* host, AddressFamily family, bool requireLoopback) {
    const Options trace{
        .mode_      = Mode::TRACE,
        .family_    = family,
        .count_     = 2,
        .first_hop_ = 2,
        .max_hops_  = 3,
        .timeout_   = 400ms};
    const Options ping{.family_ = family, .count_ = 2, .timeout_ = 400ms};
    auto          future = RunAsync(std::string(host), trace);
    const auto    direct = Run(host, ping);
    const auto    route  = future.get();

    if (direct.status_ == Status::PERMISSION_DENIED || direct.status_ == Status::UNSUPPORTED ||
        (family == AddressFamily::IPV6 && direct.status_ == Status::UNREACHABLE)) {
        Require(route.status_ == direct.status_, "ICMP modes disagree about backend availability");
        std::cout << "ICMP unavailable for " << host << " (" << direct.native_error_ << ")\n";
        Require(!requireLoopback, "IPv4 and IPv6 ICMP loopback are required");
        return;
    }
    Require(
        direct.status_ == Status::REACHED && route.status_ == Status::REACHED,
        "Both ICMP diagnostics must reach loopback");
    Require(
        direct.destination_ == host && route.destination_ == host, "Unexpected ICMP destination");
    Require(
        direct.hops_.size() == 1 && direct.hops_[0].hop_limit_ == 0,
        "Direct ping must use the system hop limit");
    Require(
        route.hops_.size() == 1 && route.hops_[0].hop_limit_ == 2,
        "Trace must start at the configured hop and stop at the destination");
    for (const auto& sample : route.hops_[0].samples_) {
        if (sample.address_ != host || !sample.rtt_) {
            std::cerr << "Expected ICMP response from " << host << ", got '" << sample.address_
                      << "' (status " << static_cast<int>(sample.status_) << ", native "
                      << sample.native_error_ << ", RTT " << sample.rtt_.has_value() << ")\n";
            std::exit(1);
        }
    }
    const auto stats = route.hops_[0].GetStatistics();
    Require(
        stats.sent_ == 2 && stats.received_ == 2 && stats.loss_percent_ == 0,
        "Unexpected hop statistics");
}

#if !defined(_WIN32)
/**
 * @brief Exercise time-exceeded matching and rejection of unrelated or truncated ICMP quotes.
 * @param family IP version used for the synthetic ICMP packet.
 */
void CheckQuotedIcmp(AddressFamily family) {
    // Router errors carry an eight-byte ICMP header followed by the original IP and Echo headers.
    const bool                        ipv6       = family == AddressFamily::IPV6;
    const std::size_t                 ipSize     = ipv6 ? 40 : 20;
    const std::size_t                 echoOffset = 8 + ipSize;
    const std::array<std::uint8_t, 8> request{
        static_cast<std::uint8_t>(ipv6 ? 128 : 8),
        0,
        0,
        0,
        0x12,
        0x34,
        0x56,
        0x78,
    };
    std::array<std::uint8_t, 56> bytes{};
    bytes[0] = ipv6 ? 3 : 11;
    bytes[8] = ipv6 ? 0x60 : 0x45;
    if (ipv6) {
        bytes[13] = static_cast<std::uint8_t>(request.size());
        bytes[14] = IPPROTO_ICMPV6;
        bytes[47] = 1;
    } else {
        bytes[11] = static_cast<std::uint8_t>(ipSize + request.size());
        bytes[17] = IPPROTO_ICMP;
        bytes[24] = 127;
        bytes[27] = 1;
    }
    std::copy(request.begin(), request.end(), bytes.begin() + echoOffset);

    Detail::Address target;
    Require(
        Detail::Resolve(ipv6 ? "::1" : "127.0.0.1", {.family_ = family}, target) == 0,
        "Quoted-packet fixture address failed to resolve");
    const auto packet = std::span(bytes).first(echoOffset + request.size());
    Require(
        Detail::MatchIcmp(packet, request, target, target) == Status::HOP_LIMIT,
        "Matching Time Exceeded did not identify the trace hop");
    Require(
        !Detail::MatchIcmp(packet.first(packet.size() - 1), request, target, target),
        "Truncated ICMP quote was accepted");
    // A quote cannot describe an Echo Header outside the original packet's declared length.
    auto& length = bytes[ipv6 ? 13 : 11];
    --length;
    Require(
        !Detail::MatchIcmp(packet, request, target, target),
        "Quote exceeding the original packet length was accepted");
    ++length;
    auto wrongFamily               = target;
    wrongFamily.storage_.ss_family = ipv6 ? AF_INET : AF_INET6;
    Require(
        !Detail::MatchIcmp(packet, request, target, wrongFamily),
        "ICMP error from an incompatible address family was accepted");
    auto shortAddress  = target;
    shortAddress.size_ = 1;
    Require(
        !Detail::MatchIcmp(packet, request, target, shortAddress),
        "ICMP error with truncated responder address was accepted");
    bytes[echoOffset + 7] ^= 1;
    Require(
        !Detail::MatchIcmp(packet, request, target, target),
        "ICMP quote with an unrelated sequence was accepted");
}
#endif

/**
 * @brief Run a batch through the named entry points and verify independent results.
 */
void CheckNamedProbes() {
    const auto ping  = Ping("127.0.0.1");
    auto       trace = TraceAsync("127.0.0.1");
    if (ping.status_ == Status::PERMISSION_DENIED || ping.status_ == Status::UNSUPPORTED) {
        Require(trace.get().status_ == ping.status_, "Named ICMP modes disagree about support");
        return;
    }
    Require(
        ping.IsSuccessful() && ping.hops_.size() == 1 && ping.hops_[0].samples_.size() == 3,
        "Named ping must record three loopback attempts");
    const auto route = trace.get();
    Require(
        route.status_ == Status::REACHED && route.hops_.size() == 1 &&
            route.hops_[0].samples_.size() == 1,
        "Named trace must record one probe at the loopback hop");

    std::vector<std::future<Result>> pending;
    for (int index = 0; index < 48; ++index) {
        pending.push_back(PingAsync(std::string("127.0.0.1")));
    }
    for (auto& job : pending) {
        Require(job.wait_for(2s) == std::future_status::ready, "Queued ping did not complete");
        Require(job.get().status_ == Status::REACHED, "Concurrent ping missed its own reply");
    }
}

/**
 * @brief Verify an expired probe deadline completes without attempting a TCP handshake.
 */
void CheckAsyncDeadline() {
    std::promise<Result> completed;
    auto                 future   = completed.get_future();
    const auto           rejected = Detail::TrySubmitProbe(
        "127.0.0.1",
        {.mode_ = Mode::TCP_CONNECT, .numeric_only_ = true},
        {},
        [&completed](Result&& result, std::exception_ptr) {
            completed.set_value(std::move(result));
        },
        false,
        Detail::Clock::now() - 1ms);
    Require(
        !rejected && future.wait_for(2s) == std::future_status::ready,
        "An expired diagnostic was not completed");
    const auto result = future.get();
    Require(
        result.status_ == Status::TIMEOUT && result.hops_.empty(),
        "An expired diagnostic started a network operation");
}

/**
 * @brief Cancel a pending hostname lookup and ignore its late completion.
 */
void CheckResolvingCancellation() {
    const auto              resolution = std::make_shared<Detail::HostResolution>();
    const auto              completed  = std::make_shared<std::promise<Result>>();
    auto                    result     = completed->get_future();
    XOS::Common::StopSource stop;

    // Simulate a name service that has started and will return after the caller cancels.
    const auto admission = Detail::QueueHostProbe(
        resolution,
        {.mode_ = Mode::TCP_CONNECT},
        stop.get_token(),
        [completed](Result&& result, std::exception_ptr) {
            completed->set_value(std::move(result));
        },
        false,
        Detail::Clock::time_point::max());
    Require(!admission, "Lookup was not admitted");

    // More unresolved names than native I/O slots must not block numeric admission.
    std::vector<std::future<Result>> lookups;
    for (int index = 0; index < 40; ++index) {
        const auto reply   = std::make_shared<std::promise<Result>>();
        const auto pending = std::make_shared<Detail::HostResolution>();
        lookups.push_back(reply->get_future());
        Require(
            !Detail::QueueHostProbe(
                pending,
                {},
                stop.get_token(),
                [reply](Result&& result, std::exception_ptr) {
                    reply->set_value(std::move(result));
                },
                false,
                Detail::Clock::time_point::max()),
            "Pending hostname was not admitted");
    }
    const auto numericCompletion = std::make_shared<std::promise<Result>>();
    auto       numericResult     = numericCompletion->get_future();
    const auto numeric           = Detail::TrySubmitProbe(
        "127.0.0.1",
        {.numeric_only_ = true},
        {},
        [numericCompletion](Result&& result, std::exception_ptr) {
            numericCompletion->set_value(std::move(result));
        },
        true,
        Detail::Clock::now() - 1ms);
    Require(
        !numeric && numericResult.wait_for(2s) == std::future_status::ready &&
            numericResult.get().status_ == Status::TIMEOUT,
        "Unresolved hostnames consumed native I/O admission slots");

    stop.request_stop();
    for (auto& lookup : lookups) {
        Require(
            lookup.wait_for(2s) == std::future_status::ready &&
                lookup.get().status_ == Status::CANCELLED,
            "A pending lookup was not cancelled");
    }
    Require(
        result.wait_for(2s) == std::future_status::ready, "Pending lookup delayed cancellation");
    const auto cancelled = result.get();
    Require(
        cancelled.status_ == Status::CANCELLED && cancelled.hops_.empty() &&
            resolution->stop_.stop_requested(),
        "Cancelling a hostname diagnostic must release its slot and cancel queued resolution");

    // A late result must not start a probe or attempt to complete the same promise again.
    Require(Detail::Resolve("127.0.0.1", {}, resolution->address_) == 0, "Cannot resolve fixture");
    Detail::PublishHostResolution(*resolution, Result{.status_ = Status::REACHED});
    Detail::PublishHostResolution(*resolution, Result{.status_ = Status::RESOLUTION_FAILED});
    Require(
        resolution->result_.status_ == Status::REACHED,
        "A second lookup publication overwrote the first outcome");
}

/**
 * @brief Exercise admission, cancellation and slot recovery on the real reactor queue.
 */
void CheckReactorPressure() {
    XOS::Common::StopSource          stop;
    std::vector<std::future<Result>> queued;
    for (std::size_t index = 0; index < Detail::kDiagnosticQueueLimit; ++index) {
        const auto holder = std::make_shared<std::promise<Result>>();
        queued.push_back(holder->get_future());
        const auto rejection = Detail::QueueHostProbe(
            std::make_shared<Detail::HostResolution>(),
            {},
            stop.get_token(),
            [holder](Result&& result, std::exception_ptr error) {
                if (error) {
                    holder->set_exception(std::move(error));
                } else {
                    holder->set_value(std::move(result));
                }
            },
            false,
            Detail::Clock::time_point::max());
        Require(!rejection, "Reactor rejected a lookup before reaching capacity");
    }

    auto excess = PingAsync("127.0.0.1");
    Require(
        excess.wait_for(1s) == std::future_status::ready && excess.get().status_ == Status::BUSY,
        "A saturated reactor must return BUSY");
    stop.request_stop();
    for (auto& future : queued) {
        Require(
            future.wait_for(2s) == std::future_status::ready &&
                future.get().status_ == Status::CANCELLED,
            "Cancellation did not retire an operation from the full queue");
    }

    const auto result = Ping("127.0.0.1");
    Require(
        result.IsSuccessful() || result.status_ == Status::PERMISSION_DENIED ||
            result.status_ == Status::UNSUPPORTED,
        "Reactor did not recover after saturation");
}

/**
 * @brief Check deterministic loss and latency values with a missing reply between two replies.
 */
void CheckStatistics() {
    const Hop hop{
        .hop_limit_ = 1,
        .samples_   = {
                       {.status_ = Status::HOP_LIMIT, .rtt_ = 10us},
                       {.status_ = Status::TIMEOUT},
                       {.status_ = Status::HOP_LIMIT, .rtt_ = 30us}}
    };
    const auto stats = hop.GetStatistics();
    Require(stats.sent_ == 3 && stats.received_ == 2, "Incorrect completed probe counts");
    Require(stats.loss_percent_ > 33.3 && stats.loss_percent_ < 33.4, "Incorrect packet loss");
    Require(
        stats.minimum_ == 10us && stats.mean_ == 20us && stats.maximum_ == 30us,
        "Incorrect latency statistics");
}

}  // namespace

/**
 * @brief Run local diagnostics and validate argument and cancellation semantics.
 * @param argc Number of arguments.
 * @param argv Optional strict loopback flag.
 * @return Zero on success.
 */
int main(int argc, char** argv) {
    const bool requireLoopback = argc == 2 && std::string_view(argv[1]) == "--require-loopback";
    Require(argc == 1 || requireLoopback, "Usage: link_probe_tests [--require-loopback]");
    Require(IsSupported(), "Missing native test backend");
#if defined(_WIN32)
    constexpr int kMissingOption = WSAENOPROTOOPT;
#else
    constexpr int kMissingOption = ENOPROTOOPT;
#endif
    const auto missing = Detail::SocketError(kMissingOption);
    Require(
        missing.status_ == Status::UNSUPPORTED && missing.native_error_ == kMissingOption,
        "A missing socket option must preserve its native error and report unsupported");
    Require(Run("").status_ == Status::INVALID_ARGUMENT, "Empty host accepted");
    Require(
        Run(std::string_view("x\0y", 3)).status_ == Status::INVALID_ARGUMENT,
        "Host with an embedded NUL accepted");
    Require(
        Run("127.0.0.1", {.mode_ = Mode::TRACE, .max_hops_ = 256}).status_ ==
            Status::INVALID_ARGUMENT,
        "Out-of-range hop limit accepted");
    Require(
        CheckTcp("127.0.0.1", 0).status_ == Status::INVALID_ARGUMENT, "Missing TCP port accepted");
    Require(
        CheckTcpAsync("127.0.0.1", 65537).get().status_ == Status::INVALID_ARGUMENT,
        "Out-of-range TCP port must not wrap to a different service");
    Require(
        Run("0.0.0.0").status_ == Status::RESOLUTION_FAILED,
        "Unspecified address accepted as a destination");
    Require(
        Run("localhost", {.numeric_only_ = true}).status_ == Status::RESOLUTION_FAILED,
        "A hostname was accepted in numeric-only mode");

    XOS::Common::StopSource stop;
    stop.request_stop();
    const auto cancelled = RunAsync("localhost", {}, stop.get_token()).get();
    Require(
        cancelled.status_ == Status::CANCELLED && cancelled.hops_.empty(),
        "Cancellation must take effect before starting network I/O");

    CheckStatistics();
    CheckNamedProbes();
    CheckAsyncDeadline();
    CheckResolvingCancellation();
    CheckReactorPressure();
#if !defined(_WIN32)
    CheckQuotedIcmp(AddressFamily::IPV4);
    CheckQuotedIcmp(AddressFamily::IPV6);
#endif
    CheckTcpLoopback(AddressFamily::IPV4, requireLoopback);
    CheckTcpLoopback(AddressFamily::IPV6, requireLoopback);
    CheckIcmp("127.0.0.1", AddressFamily::IPV4, requireLoopback);
    CheckIcmp("::1", AddressFamily::IPV6, requireLoopback);
    return 0;
}
