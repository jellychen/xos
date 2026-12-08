/**
 * @file link-probe-tests.cc
 * @brief Verifies diagnostic entry points and results using local sockets.
 */

#include <link-probe/link-probe.h>

#include "../../components/link-probe/async-worker.h"
#include "../../components/link-probe/backend/socket.h"
#if !defined(_WIN32)
#include "../../components/link-probe/backend/posix/icmp.h"
#endif

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdlib>
#include <future>
#include <iostream>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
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
 * @brief Start a TCP listener on a private ephemeral port and test open and refused handshakes.
 * @param family IP version to test.
 */
void CheckTcpLoopback(AddressFamily family) {
    const bool  ipv6 = family == AddressFamily::IPV6;
    const char* host = ipv6 ? "::1" : "127.0.0.1";
    Options options{.mode_ = Mode::TCP_CONNECT, .family_ = family, .count_ = 1, .timeout_ = 500ms};

    // Let the OS choose the port, and release it only after checking the open service.
    {
        const Detail::Socket listener(socket(ipv6 ? AF_INET6 : AF_INET, SOCK_STREAM, IPPROTO_TCP));
        if (listener.Get() == Detail::kInvalidSocket && ipv6) {
            std::cout << "IPv6 TCP unavailable (" << Detail::GetSocketError() << ")\n";
            return;
        }
        Require(listener.Get() != Detail::kInvalidSocket, "Unable to allocate a TCP test socket");

        Detail::Address local;
        Require(Detail::Resolve(host, options, local) == 0, "Loopback address failed to resolve");
        auto* port = ipv6 ? &reinterpret_cast<sockaddr_in6*>(local.Data())->sin6_port
                          : &reinterpret_cast<sockaddr_in*>(local.Data())->sin_port;
        *port      = 0;
        if (bind(listener.Get(), local.Data(), local.size_) != 0) {
            const auto error = Detail::SocketError(Detail::GetSocketError());
            if (ipv6 &&
                (error.status_ == Status::UNREACHABLE || error.status_ == Status::UNSUPPORTED)) {
                std::cout << "IPv6 loopback unavailable (" << error.native_error_ << ")\n";
                return;
            }
            std::cerr << "Loopback bind failed (" << error.native_error_ << ")\n";
            std::exit(1);
        }
        Require(getsockname(listener.Get(), local.Data(), &local.size_) == 0, "Port lookup failed");
        options.port_ = ntohs(*port);

        Require(listen(listener.Get(), 2) == 0, "Unable to listen on the test socket");
        const auto connected = CheckTcpAsync(std::string(host), options.port_).get();
        Require(connected.status_ == Status::REACHED, "Expected a successful TCP handshake");
        Require(connected.destination_ == host, "Unexpected TCP destination");
        Require(
            connected.hops_.size() == 1 && connected.hops_[0].GetStatistics().received_ == 1,
            "TCP success must record the handshake timing");
    }

    const auto refused = CheckTcp(host, options.port_);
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
 */
void CheckIcmp(const char* host, AddressFamily family) {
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
        Require(sample.address_ == host && sample.rtt_.has_value(), "Missing ICMP response data");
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
 * @brief Verify that releasing a job's last future leaves the caller free to continue.
 */
void CheckNonBlockingRelease() {
    const auto         started  = std::make_shared<std::promise<void>>();
    const auto         finished = std::make_shared<std::promise<void>>();
    std::promise<void> release;
    auto               running    = started->get_future();
    auto               completion = finished->get_future();
    {
        auto discarded = Detail::QueueDiagnostic(Detail::DiagnosticJob(
            [started, finished, gate = release.get_future().share()](XOS::Common::StopToken) {
                started->set_value();
                gate.wait();
                finished->set_value();
                return Result{.status_ = Status::REACHED};
            }));
        Require(running.wait_for(2s) == std::future_status::ready, "Queued work did not start");
    }
    // A blocking future destructor would prevent the caller from ever opening this gate.
    release.set_value();
    Require(completion.wait_for(2s) == std::future_status::ready, "Released job did not finish");
}

/**
 * @brief Verify cancellation and capacity while every worker is deliberately occupied.
 */
void CheckQueuePressure() {
    // Gate all available workers so completion cannot depend on network timing.
    const auto workers =
        std::clamp(std::thread::hardware_concurrency(), 1u, Detail::kDiagnosticWorkers);
    std::promise<void>               release;
    const auto                       gate = release.get_future().share();
    std::vector<std::future<Result>> active;
    std::vector<std::future<void>>   entered;
    for (unsigned index = 0; index < workers; ++index) {
        auto started = std::make_shared<std::promise<void>>();
        entered.push_back(started->get_future());
        active.push_back(Detail::QueueDiagnostic([gate, started](XOS::Common::StopToken) {
            started->set_value();
            gate.wait();
            return Result{.status_ = Status::REACHED};
        }));
    }
    for (auto& entry : entered) {
        if (entry.wait_for(2s) != std::future_status::ready) {
            release.set_value();
            Require(false, "All workers must be active before filling the queue");
        }
    }

    XOS::Common::StopSource          stop;
    auto                             cancelled = PingAsync("127.0.0.1", stop.get_token());
    std::vector<std::future<Result>> pending;
    for (std::size_t index = 1; index < Detail::kDiagnosticQueueLimit; ++index) {
        pending.push_back(Detail::QueueDiagnostic(
            [](XOS::Common::StopToken) { return Result{.status_ = Status::REACHED}; }));
    }
    const auto immediate = Detail::TryStartDiagnostic(
        [](XOS::Common::StopToken) { return Result{.status_ = Status::REACHED}; });
    auto       excess = PingAsync("127.0.0.1");
    const bool rejected =
        excess.wait_for(100ms) == std::future_status::ready && excess.get().status_ == Status::BUSY;
    stop.request_stop();
    const bool cancelledWhileQueued = cancelled.wait_for(100ms) == std::future_status::ready &&
                                      cancelled.get().status_ == Status::CANCELLED;
    auto replacement = Detail::QueueDiagnostic(
        [](XOS::Common::StopToken) { return Result{.status_ = Status::REACHED}; });

    // Release the workers before asserting to keep failure paths free of blocked tasks.
    release.set_value();
    Require(immediate == Status::BUSY, "Immediate submission reserved a busy worker");
    Require(rejected, "A saturated queue must reject excess work without waiting");
    Require(cancelledWhileQueued, "Queued cancellation must complete while workers are occupied");
    Require(replacement.get().IsSuccessful(), "Cancellation did not recover a queue slot");
    for (auto& job : active) {
        Require(job.get().IsSuccessful(), "Queue pressure interrupted an active job");
    }
    for (auto& job : pending) {
        Require(job.get().IsSuccessful(), "Queue pressure lost an admitted job");
    }
}

/**
 * @brief Race submissions and worker claims against cancellation from another thread.
 */
void CheckCancellationRace() {
    constexpr std::size_t                          kRequests = 128;
    std::array<XOS::Common::StopSource, kRequests> sources;
    std::array<std::future<Result>, kRequests>     results;
    std::thread                                    cancelling([&] {
        for (auto& source : sources) {
            source.request_stop();
            std::this_thread::yield();
        }
    });
    for (std::size_t index = 0; index < sources.size(); ++index) {
        const auto token = sources[index].get_token();
        results[index]   = Detail::QueueDiagnostic(
            [token](XOS::Common::StopToken) {
                return Result{
                      .status_ = token.stop_requested() ? Status::CANCELLED : Status::REACHED};
            },
            token);
    }
    cancelling.join();
    for (auto& result : results) {
        Require(
            result.wait_for(2s) == std::future_status::ready,
            "A cancellation race left a future pending");
        const auto status = result.get().status_;
        Require(
            status == Status::REACHED || status == Status::CANCELLED,
            "A cancellation race produced an unexpected status");
    }
}

/**
 * @brief Test that exceptions propagate through futures and leave workers available.
 */
void CheckWorkerRecovery() {
    auto failure    = Detail::QueueDiagnostic([](XOS::Common::StopToken) -> Result {
        throw std::runtime_error("diagnostic fixture failure");
    });
    bool propagated = false;
    try {
        (void)failure.get();
    } catch (const std::runtime_error&) {
        propagated = true;
    }
    Require(propagated, "Worker exception was lost");
    const auto recovered = Detail::QueueDiagnostic([](XOS::Common::StopToken) {
                               return Result{.status_ = Status::REACHED};
                           }).get();
    Require(recovered.IsSuccessful(), "A failed task stalled the queue");

    const auto published  = std::make_shared<std::promise<void>>();
    auto       completion = published->get_future();
    const auto immediate = Detail::TryStartDiagnostic(
        [](XOS::Common::StopToken) { return Result{.status_ = Status::REACHED}; },
        [published](const Result&, std::exception_ptr failure) noexcept {
            if (failure) {
                published->set_exception(std::move(failure));
            } else {
                published->set_value();
            }
        });
    Require(!immediate, "Immediate submission did not recover an idle worker");
    Require(
        completion.wait_for(2s) == std::future_status::ready,
        "Immediate submission did not run on the reserved worker");
    completion.get();
}

/**
 * @brief Verify that an immediate completion can reserve the worker that produced it.
 */
void CheckImmediateCompletionReleasesWorker() {
    const auto workers = std::clamp(std::thread::hardware_concurrency(), 1u, Detail::kDiagnosticWorkers);
    std::promise<void>               release;
    const auto                       gate = release.get_future().share();
    std::vector<std::future<Result>> active;
    for (unsigned index = 1; index < workers; ++index) {
        const auto entered = std::make_shared<std::promise<void>>();
        auto       started = entered->get_future();
        active.push_back(Detail::QueueDiagnostic([gate, entered](XOS::Common::StopToken) {
            entered->set_value();
            gate.wait();
            return Result{.status_ = Status::REACHED};
        }));
        if (started.wait_for(2s) != std::future_status::ready) {
            release.set_value();
            Require(false, "Could not occupy the other diagnostic workers");
        }
    }

    const auto published = std::make_shared<std::promise<bool>>();
    auto       completed = published->get_future();
    const auto success = [](XOS::Common::StopToken) { return Result{.status_ = Status::REACHED}; };
    const auto rejected = Detail::TryStartDiagnostic(success,
        [published, success](const Result& result, std::exception_ptr failure) noexcept {
            try {
                if (failure || !result.IsSuccessful()) {
                    published->set_value(false);
                    return;
                }
                const auto next = Detail::TryStartDiagnostic(success,
                    [published](const Result& retried, std::exception_ptr retryFailure) noexcept {
                        published->set_value(!retryFailure && retried.IsSuccessful());
                    });
                if (next) {
                    published->set_value(false);
                }
            } catch (...) {
                published->set_exception(std::current_exception());
            }
        });
    const bool ready = !rejected && completed.wait_for(2s) == std::future_status::ready;
    release.set_value();
    for (auto& job : active) {
        Require(job.get().IsSuccessful(), "A gated worker lost its result");
    }
    Require(ready && completed.get(), "Completion was published before its slot was returned");
}

/**
 * @brief Exercise socket deadlines and cancellation without depending on a remote peer.
 */
void CheckSocketWait() {
    const Detail::Socket socket(::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP));
    Require(socket.Get() != Detail::kInvalidSocket, "Unable to allocate a test socket");
    Detail::Address local;
    Require(Detail::Resolve("127.0.0.1", {}, local) == 0, "Cannot resolve echo wait fixture");
    Require(
        bind(socket.Get(), local.Data(), local.size_) == 0, "Cannot bind the cancellation fixture");
    int error = 0;
    Require(
        Detail::WaitSocket(socket.Get(), false, Detail::Clock::now() + 10ms, {}, error) ==
            Detail::WaitStatus::TIMEOUT,
        "A silent socket must time out");

    XOS::Common::StopSource          stop;
    std::promise<void>               entered;
    std::promise<Detail::WaitStatus> response;
    auto                             started   = entered.get_future();
    auto                             completed = response.get_future();
    std::thread                      waiting([&] {
        entered.set_value();
        response.set_value(Detail::WaitSocket(
            socket.Get(), false, Detail::Clock::now() + 2s, stop.get_token(), error));
    });
    started.wait();
    const bool waitingForData = completed.wait_for(10ms) == std::future_status::timeout;
    stop.request_stop();
    const bool stopped = completed.wait_for(500ms) == std::future_status::ready;
    waiting.join();
    Require(
        waitingForData && stopped && completed.get() == Detail::WaitStatus::CANCELLED,
        "An active socket wait must honor cancellation before its deadline");

#if !defined(_WIN32)
    const auto invalid = std::numeric_limits<Detail::SocketHandle>::max();
    Require(
        Detail::WaitSocket(invalid, false, Detail::Clock::now() + 500ms, {}, error) ==
            Detail::WaitStatus::POLL_FAILED,
        "An invalid descriptor must report a socket error");
#endif
}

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
    for (int index = 0; index < 12; ++index) {
        pending.push_back(PingAsync(std::string("127.0.0.1")));
    }
    for (auto& job : pending) {
        Require(job.wait_for(2s) == std::future_status::ready, "Queued ping did not complete");
        Require(job.get().status_ == Status::REACHED, "Concurrent ping missed its own reply");
    }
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
 * @return Zero on success.
 */
int main() {
    Require(IsSupported(), "Missing native test backend");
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
    CheckNonBlockingRelease();
    CheckQueuePressure();
    CheckCancellationRace();
    CheckWorkerRecovery();
    CheckImmediateCompletionReleasesWorker();
    CheckSocketWait();
    CheckNamedProbes();
#if !defined(_WIN32)
    CheckQuotedIcmp(AddressFamily::IPV4);
    CheckQuotedIcmp(AddressFamily::IPV6);
#endif
    CheckTcpLoopback(AddressFamily::IPV4);
    CheckTcpLoopback(AddressFamily::IPV6);
    CheckIcmp("127.0.0.1", AddressFamily::IPV4);
    CheckIcmp("::1", AddressFamily::IPV6);
    return 0;
}
