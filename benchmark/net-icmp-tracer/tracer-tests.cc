/**
 * @file tracer-tests.cc
 * @brief Exercises the tracer entry points with loopback and unsupported platforms.
 */

#include <net-icmp-tracer/icmp-tracer.h>

#include <chrono>
#include <cstdlib>
#include <future>
#include <iostream>
#include <memory>
#include <string>
#include <thread>
#include <utility>

namespace {
using namespace XOS::NetIcmpTracer;
using namespace std::chrono_literals;

/**
 * @brief End the test with an explanation when an expectation fails.
 * @param condition Whether the expectation was met.
 * @param description Message printed on failure.
 */
void Require(bool condition, const char* description) {
    if (!condition) {
        std::cerr << description << '\n';
        std::exit(1);
    }
}

/**
 * @brief Check that a single-hop result obeys the loopback or unsupported contract.
 * @param result Completed loopback trace.
 * @param target Numeric loopback address that should reply.
 */
void CheckLoopback(const TraceResult& result, std::string_view target) {
#if defined(XOS_ICMP_TRACER_EXPECT_UNSUPPORTED)
    Require(result.status_ == TraceStatus::UNSUPPORTED, "Stub must report unsupported");
#else
    // Some runners disable ICMP sockets or IPv6 entirely.
    if (result.status_ != TraceStatus::REACHED) {
        Require(
            result.status_ == TraceStatus::PERMISSION_DENIED ||
                result.status_ == TraceStatus::UNSUPPORTED ||
                (target == "::1" && result.status_ == TraceStatus::UNREACHABLE),
            "Loopback hit an unexpected failure");
        std::cout << "ICMP unavailable for " << target << " (native error " << result.native_error_
                  << ")\n";
    }
#endif
    if (result.status_ != TraceStatus::REACHED) {
        Require(result.hops_.empty(), "An unavailable socket must have no hops");
        return;
    }

    Require(result.destination_ == target, "Unexpected loopback destination");
    Require(result.hops_.size() == 1, "Loopback must finish after the first probe");
    const auto& hop = result.hops_.front();
    Require(hop.hop_limit_ == 1, "First probe must use a hop limit of one");
    Require(hop.status_ == HopStatus::ECHO_REPLY, "Loopback must end with an Echo Reply");
    Require(hop.address_ == target, "Loopback responder did not match the destination");
    Require(hop.round_trip_time_ >= 0us, "Round-trip time cannot be negative");
}

/**
 * @brief Submit a trace from a temporary hostname and return a handle to its result.
 * @param target Borrowed address copied by the async API.
 * @param options Trace settings copied by the async API.
 * @return Future fulfilled from the completion callback.
 */
std::future<TraceResult> StartTrace(const std::string& target, const TraceOptions& options) {
    const auto completion = std::make_shared<std::promise<TraceResult>>();
    auto       result     = completion->get_future();
    const auto caller     = std::this_thread::get_id();
    const bool submitted  = TraceAsync(
        target,
        [completion, caller](TraceResult trace) {
#if defined(XOS_ICMP_TRACER_EXPECT_UNSUPPORTED)
            Require(std::this_thread::get_id() == caller, "Stub should complete inline");
#else
            Require(std::this_thread::get_id() != caller, "Trace should run off the caller thread");
#endif
            completion->set_value(std::move(trace));
        },
        options);
    Require(submitted, "Trace with a valid completion was rejected");
    return result;
}

}  // namespace

/**
 * @brief Verify argument validation and synchronous and concurrent asynchronous tracing.
 * @return Zero when all expectations are met.
 */
int main() {
    TraceOptions options;
    options.max_hops_ = 2;
    options.timeout_  = 500ms;

    Require(Trace("").status_ == TraceStatus::INVALID_ARGUMENT, "Empty destination accepted");
    Require(
        Trace(std::string_view("a\0b", 3)).status_ == TraceStatus::INVALID_ARGUMENT,
        "Embedded NUL accepted");
    options.max_hops_ = 256;
    Require(
        Trace("127.0.0.1", options).status_ == TraceStatus::INVALID_ARGUMENT,
        "Hop limit outside the IP range accepted");
    options.max_hops_ = 2;
    options.timeout_  = 0ms;
    Require(
        Trace("127.0.0.1", options).status_ == TraceStatus::INVALID_ARGUMENT,
        "Zero per-hop timeout accepted");
    options.timeout_ = 500ms;

    Require(!TraceAsync("127.0.0.1", {}), "Empty completion accepted");

    const auto caller = std::this_thread::get_id();
    int callbacks = 0;
    options.timeout_ = 60001ms;
    Require(TraceAsync("127.0.0.1", [&](TraceResult result) {
        Require(std::this_thread::get_id() == caller, "Invalid input must complete inline");
        Require(result.status_ == TraceStatus::INVALID_ARGUMENT && result.hops_.empty(),
                "Invalid timeout produced a trace");
        ++callbacks;
    }, options), "Invalid input must still deliver its error");
    Require(callbacks == 1, "Expected exactly one inline completion");
    options.timeout_ = 500ms;
    options.family_ = static_cast<AddressFamily>(-1);
    Require(Trace("127.0.0.1", options).status_ == TraceStatus::INVALID_ARGUMENT,
            "Unknown address family accepted");

    options.family_ = AddressFamily::IPV4;
    CheckLoopback(Trace("127.0.0.1", options), "127.0.0.1");
    // The temporary input strings expire before these futures are retrieved.
    auto ipv4       = StartTrace(std::string("127.0.0.1"), options);
    auto otherIpv4  = StartTrace(std::string("127.0.0.1"), options);
    options.family_ = AddressFamily::IPV6;
    auto ipv6       = StartTrace(std::string("::1"), options);

    Require(ipv4.wait_for(3s) == std::future_status::ready, "IPv4 completion timed out");
    Require(otherIpv4.wait_for(3s) == std::future_status::ready, "Concurrent IPv4 timed out");
    Require(ipv6.wait_for(3s) == std::future_status::ready, "IPv6 completion timed out");
    CheckLoopback(ipv4.get(), "127.0.0.1");
    CheckLoopback(otherIpv4.get(), "127.0.0.1");
    CheckLoopback(ipv6.get(), "::1");
    return 0;
}
