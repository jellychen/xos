/**
 * @file ssdp-test.cc
 * @brief Checks discovery routing, bounded parsing, deadlines and callback delivery.
 */

#include "async-callback-test.h"
#include <net/core/error.h>
#include <net/net.h>

#include <iostream>
#include <thread>

namespace {

using namespace std::chrono_literals;
using namespace Net;

/**
 * @brief Fail the test with a diagnostic when an assertion does not hold.
 * @param condition Assertion result.
 * @param diagnostic Description of the expected behavior.
 */
void Expect(bool condition, const char* diagnostic) {
    if (!condition) {
        throw std::runtime_error(diagnostic);
    }
}

/**
 * @brief Check deduplication and the decoded metadata returned by the fixture.
 * @param devices Advertisements retained by the client.
 */
void CheckDevices(const SsdpClient::Devices& devices) {
    Expect(devices.size() == 2, "SSDP did not return exactly two distinct advertisements");
    for (const auto& device : devices) {
        Expect(
            device.search_target_ == "upnp:rootdevice",
            "SSDP accepted an unrelated search response");
        Expect(device.server_ == "Fixture/1.0 UPnP/1.1", "SSDP lost the Server field");
        Expect(device.max_age_ == 1800s, "SSDP did not parse the advertised cache lifetime");
    }
    Expect(
        devices[0].usn_ == "uuid:fixture-one::upnp:rootdevice",
        "SSDP reordered response identities");
    Expect(
        devices[0].location_.ends_with("/one.xml") && devices[1].location_.ends_with("/two.xml"),
        "SSDP did not retain description locations");
}

/**
 * @brief Exercise the three discovery entry points against a controlled unicast fixture.
 * @param port Local fixture port.
 */
void CheckDiscovery(std::uint16_t port) {
    SsdpOptions options{
        .search_target_ = "upnp:rootdevice",
        .address_       = "127.0.0.1",
        .port_          = port,
        .timeout_       = 750ms,
        .max_results_   = 2};
    CheckDevices(SsdpClient::Discover(options));
    CheckDevices(SsdpClient::DiscoverAsync(options).get());
    CheckDevices(TestSupport::CallbackResult<SsdpClient::Devices>([&](auto callback) {
        return SsdpClient::DiscoverWithCallback(std::move(callback), options);
    }));

    const auto      caller = std::this_thread::get_id();
    std::thread::id callbackThread;
    auto            callback = [&](SsdpClient::Devices devices, std::exception_ptr failure) {
        Expect(!failure, "SSDP result callback received an unexpected error");
        CheckDevices(devices);
        const auto current = std::this_thread::get_id();
        Expect(current != caller, "SSDP called the handler on the submitting thread");
        if (callbackThread == std::thread::id{}) {
            callbackThread = current;
        }
        Expect(callbackThread == current, "SSDP callbacks used more than one thread");
    };
    SsdpClient::DiscoverAsync(callback, options).get();
    SsdpClient::DiscoverAsync(callback, options).get();

#if NXR_NET_HAS_PING
    PingClient ping;
    ping.PingAsync(
            "",
            [&](PingResult result) {
                Expect(
                    result.status_ == PingStatus::INVALID_TARGET, "Ping accepted an empty target");
                Expect(
                    std::this_thread::get_id() == callbackThread,
                    "Ping and SSDP used different callback threads");
            })
        .get();
#endif

    StopSource cancelled;
    cancelled.request_stop();
    auto finished = SsdpClient::DiscoverAsync(
        [&](SsdpClient::Devices devices, std::exception_ptr failure) {
            Expect(
                devices.empty() && static_cast<bool>(failure), "SSDP lost an early cancellation");
            Expect(
                std::this_thread::get_id() == callbackThread,
                "SSDP changed the cancellation callback thread");
            try {
                std::rethrow_exception(failure);
            } catch (const Error& error) {
                Expect(
                    error.Kind() == ErrorKind::CANCELLED,
                    "SSDP reported the wrong cancellation error");
            }
        },
        options,
        cancelled.get_token());
    finished.get();

    options.search_target_ = "urn:fixture:silent";
    options.timeout_       = 120ms;
    const auto began       = std::chrono::steady_clock::now();
    Expect(SsdpClient::Discover(options).empty(), "SSDP silence should return an empty result");
    Expect(
        std::chrono::steady_clock::now() - began >= options.timeout_,
        "SSDP ended a silent search before its deadline");

    options.timeout_ = 3s;
    StopSource active;
    auto       pending = SsdpClient::DiscoverAsync(options, active.get_token());
    Expect(
        pending.wait_for(20ms) == std::future_status::timeout,
        "SSDP silence completed unexpectedly");
    active.request_stop();
    try {
        static_cast<void>(pending.get());
        throw std::runtime_error("SSDP ignored active cancellation");
    } catch (const Error& error) {
        Expect(
            error.Kind() == ErrorKind::CANCELLED,
            "SSDP active cancellation reported the wrong failure");
    }

    options.search_target_ = "upnp:rootdevice\r\nDuplicate: field";
    try {
        static_cast<void>(SsdpClient::DiscoverAsync(options));
        throw std::runtime_error("SSDP accepted control bytes in the search target");
    } catch (const std::invalid_argument&) {
    }
}

}  // namespace

/**
 * @brief Run SSDP assertions with fixture ports provided by the Python runner.
 * @param argc Number of arguments.
 * @param argv IPv4, optional IPv6 and optional multicast ports, in that order.
 * @return Zero when discovery and its callback behavior are correct.
 */
int main(int argc, char** argv) {
    if (argc != 4) {
        return 2;
    }
    try {
        CheckDiscovery(static_cast<std::uint16_t>(std::stoi(argv[1])));
        const auto ipv6 = static_cast<std::uint16_t>(std::stoi(argv[2]));
        if (ipv6 != 0) {
            CheckDevices(SsdpClient::Discover(
                {.search_target_ = "upnp:rootdevice",
                 .address_       = "::1",
                 .port_          = ipv6,
                 .timeout_       = 750ms,
                 .max_results_   = 2}));
        }
        const auto multicast = static_cast<std::uint16_t>(std::stoi(argv[3]));
        if (multicast != 0) {
            CheckDevices(SsdpClient::Discover(
                {.search_target_  = "upnp:rootdevice",
                 .ipv4_interface_ = "127.0.0.1",
                 .port_           = multicast,
                 .timeout_        = 1s,
                 .max_results_    = 2}));
        }
        std::cout << "Net SSDP tests passed" << (ipv6 ? " with IPv6" : "")
                  << (multicast ? " and IPv4 multicast" : "") << '\n';
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
