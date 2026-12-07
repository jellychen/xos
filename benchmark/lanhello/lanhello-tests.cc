/**
 * @file lanhello-tests.cc
 * @brief Exercises DNS-SD packet handling and the public discovery API.
 */

#include <lanhello/dns-wire.h>
#include <lanhello/lanhello.h>

#include <algorithm>
#include <random>
#include <chrono>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <thread>

#ifndef _WIN32
#include <arpa/inet.h>
#endif

namespace {

using namespace std::chrono_literals;
using namespace XOS::LanHello;

/**
 * @brief Fail the current test if a required condition is false.
 * @param value Condition to check.
 * @param message Diagnostic shown after failure.
 * @throws std::runtime_error If the condition is false.
 */
void Require(bool value, const char* message) {
    if (!value) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Verify browse questions, IPv4 and IPv6 records, compression and malformed packets.
 */
void TestWire() {
    const Device service{"test-device", "LanHello 测试", 9876, {}};
    const auto   query = Detail::MakeQuery();
    Require(Detail::WantsAnswer(query, service), "Expected to answer the browse question");
    Require(
        !Detail::WantsAnswer(std::string_view(query).substr(0, 16), service),
        "A truncated browse question must be ignored");

    Detail::Interface link{4};
    sockaddr_in       ipv4{};
    ipv4.sin_family      = AF_INET;
    ipv4.sin_addr.s_addr = htonl(0xc0000209);
    std::memcpy(&link.address_, &ipv4, sizeof(ipv4));
    const auto answer  = Detail::MakeAnswer(service, link, false);
    const auto decoded = Detail::ReadAnswer(answer, 0);
    Require(
        decoded.size() == 1 && decoded.front().id_ == service.id_ &&
            decoded.front().name_ == service.name_ && decoded.front().port_ == service.port_ &&
            decoded.front().addresses_ == std::vector<std::string>{"192.0.2.9"},
        "Expected the complete IPv4 endpoint");
    for (std::size_t end = 0; end < answer.size(); ++end) {
        Require(
            Detail::ReadAnswer(std::string_view(answer).substr(0, end), 0).empty(),
            "A truncated response must be ignored");
    }

    // Publish a service bundle with a literal period inside the instance label on the wire.
    const std::string_view baseLabel = "bonjourxprobe";
    const Device           dottedService{std::string(baseLabel), "Bonjour probe", 9876, {}};
    auto                   dotted = Detail::MakeAnswer(dottedService, link, false);
    for (auto label = dotted.find(baseLabel); label != dotted.npos;
         label      = dotted.find(baseLabel, label + baseLabel.size())) {
        // The host's label has a separate identity, even when it contains the same seed.
        if (label < 9 || dotted.compare(label - 9, 9, "lanhello-") != 0) {
            dotted[label + 7] = '.';
        }
    }
    const auto dottedDevices = Detail::ReadAnswer(dotted, 0);
    Require(
        dottedDevices.size() == 1 && dottedDevices.front().id_ == "bonjour.probe" &&
            dottedDevices.front().name_ == dottedService.name_,
        "A period within a single DNS-SD instance label must be preserved");

    // Randomized deterministic edits exercise fields and compression pointers under sanitizers.
    std::mt19937 random(1161311);
    for (unsigned i = 0; i < 4096; ++i) {
        auto mutated = i % 2 == 0 ? dotted : query;
        for (unsigned change = 0; change <= i % 5; ++change) {
            mutated[random() % mutated.size()] = static_cast<char>(random() & 0xff);
        }
        const auto responses = Detail::ReadAnswer(mutated, 0);
        for (const auto& response : responses) {
            Require(
                !response.id_.empty() && !response.addresses_.empty(),
                "Decoded records must contain an identity and usable addresses");
        }
        static_cast<void>(Detail::WantsAnswer(mutated, service));
    }

    // A compressed second question points to the first question's service labels.
    auto compressed = query;
    compressed[5]   = 2;
    compressed.append("\xc0\x0c\x00\x0c\x00\x01", 6);
    Require(Detail::WantsAnswer(compressed, service), "Expected a compressed query to decode");
    compressed[query.size() + 1] = static_cast<char>(query.size());
    Require(!Detail::WantsAnswer(compressed, service), "A self-referential name must be rejected");

    sockaddr_in6 ipv6{};
    ipv6.sin6_family           = AF_INET6;
    ipv6.sin6_addr.s6_addr[0]  = 0xfe;
    ipv6.sin6_addr.s6_addr[1]  = 0x80;
    ipv6.sin6_addr.s6_addr[15] = 1;
    std::memcpy(&link.address_, &ipv6, sizeof(ipv6));
    const auto goodbye    = Detail::MakeAnswer(service, link, true);
    const auto withdrawal = Detail::ReadAnswer(goodbye, 4);
    Require(
        withdrawal.size() == 1 && withdrawal.front().port_ == 0 &&
            withdrawal.front().addresses_ == std::vector<std::string>{"fe80::1%4"},
        "Expected a withdrawal with a usable IPv6 scoped address");
    Require(Detail::ReadAnswer(goodbye, 0).empty(), "Unscoped link-local RDATA is unusable");
}

/**
 * @brief Check immediate deadlines, cancellation and failure delivery without network access.
 */
void TestInputs() {
    Require(Discover(0ms).empty(), "Zero timeout should return immediately");
    Require(DiscoverAsync(0ms).get().empty(), "Async zero timeout should return immediately");

    const Cancellation cancellation;
    cancellation.Cancel();
    Require(Discover(10s, {}, &cancellation).empty(), "A pre-canceled scan must return");

    bool failed = false;
    try {
        static_cast<void>(Discover(-1ms));
    } catch (const std::invalid_argument&) {
        failed = true;
    }
    Require(failed, "Negative timeouts must fail");

    failed = false;
    try {
        static_cast<void>(DiscoverAsync(-1ms).get());
    } catch (const std::invalid_argument&) {
        failed = true;
    }
    Require(failed, "An asynchronous scan must propagate its failure to the future");

    failed = false;
    try {
        const Advertiser invalid("\xc0\xaf", 9876);
    } catch (const std::invalid_argument&) {
        failed = true;
    }
    Require(failed, "Malformed UTF-8 must fail before opening sockets");
    failed = false;
    try {
        const Discovery invalid("Invalid port", 65537);
    } catch (const std::invalid_argument&) {
        failed = true;
    }
    Require(failed, "Discovery must reject an out-of-range port before narrowing");
}

/**
 * @brief Confirm an expected device was discovered exactly once with a usable endpoint.
 * @param devices Scan results.
 * @param id Identifier to look for.
 * @param port Expected TCP port.
 */
void CheckDevice(const std::vector<Device>& devices, std::string_view id, std::uint16_t port) {
    Require(
        std::count_if(
            devices.begin(),
            devices.end(),
            [&](const Device& device) {
                return device.id_ == id && device.port_ == port && !device.addresses_.empty();
            }) == 1,
        "Expected to discover a peer exactly once");
}

/**
 * @brief Exercise mutual discovery, timeout, cancellation and cleanup on live sockets.
 */
void TestNetwork() {
    const Discovery first("LanHello first", 9876);
    std::string     releasedId;
    {
        const Discovery second("LanHello second", 9877);
        releasedId = second.Id();
        Require(IsSupported(), "Expected a native multicast backend");
        const auto start  = std::chrono::steady_clock::now();
        const auto result = first.TryScan(450ms);
        Require(!result.error_, "A native scan must report success");
        const auto& devices = result.devices_;
        const auto  elapsed = std::chrono::steady_clock::now() - start;
        Require(elapsed >= 440ms && elapsed < 2s, "Sync scan missed its deadline");
        CheckDevice(devices, second.Id(), 9877);
        const auto secondPeer =
            std::find_if(devices.begin(), devices.end(), [&](const Device& device) {
                return device.id_ == second.Id();
            });
        const auto ipv6Count = std::count_if(
            secondPeer->addresses_.begin(),
            secondPeer->addresses_.end(),
            [](const std::string& address) { return address.find(':') != address.npos; });
        std::cout << "Discovered IPv4 addresses: " << secondPeer->addresses_.size() - ipv6Count
                  << ", IPv6 addresses: " << ipv6Count << '\n';
        Require(
            std::none_of(
                devices.begin(),
                devices.end(),
                [&](const Device& device) { return device.id_ == first.Id(); }),
            "Expected the selected self identifier to be filtered");

        auto       opposite    = second.ScanAsync(450ms);
        const auto asyncResult = opposite.GetResult();
        Require(!asyncResult.error_, "A native async scan must report success");
        CheckDevice(asyncResult.devices_, first.Id(), 9876);
        std::vector<ScanTask> concurrent;
        for (unsigned attempt = 0; attempt < 8; ++attempt) {
            concurrent.push_back(first.ScanAsync(750ms));
        }
        for (auto& task : concurrent) {
            auto collected = task.GetResult();
            Require(!collected.error_, "Concurrent scans must all complete successfully");
            CheckDevice(collected.devices_, second.Id(), 9877);
        }
        Require(
            !first.PublicationError() && !second.PublicationError(),
            "Expected both advertisers to remain healthy");
    }

    auto ready = first.ScanAsync(0ms);
    Require(
        ready.IsReady() && ready.Get().empty() && !ready.IsReady(),
        "A zero-timeout task must already have an empty single-consumer result");

    auto pending = first.ScanAsync(10s);
    auto moved   = std::move(pending);
    pending.Cancel();
    std::this_thread::sleep_for(120ms);
    Require(!moved.IsReady(), "Canceling a moved-from task must not affect its new owner");
    moved.Cancel();
    const auto cancelTime = std::chrono::steady_clock::now();
    const auto remaining  = moved.Get();
    Require(
        std::chrono::steady_clock::now() - cancelTime < 600ms,
        "Cancellation did not release the async scan promptly");

    const auto beforeDrop = std::chrono::steady_clock::now();
    {
        auto abandoned = first.ScanAsync(10s);
    }
    Require(
        std::chrono::steady_clock::now() - beforeDrop < 600ms,
        "Dropping an async task must cancel the scan before waiting for its worker");
    Require(
        std::none_of(
            remaining.begin(),
            remaining.end(),
            [&](const Device& device) { return device.id_ == releasedId; }),
        "A stopped publication was discovered by a new scan");
}

/**
 * @brief Run one side of a cross-process discovery check until stdin closes.
 * @param name Display name of this independently published test peer.
 */
void RunPeer(std::string_view name) {
    const Discovery peer(name, 36541);
    Require(!peer.PublicationError(), "Could not publish the test peer");
    std::cout << "READY " << peer.Id() << std::endl;
    for (std::string command; std::getline(std::cin, command);) {
        Require(command == "scan", "Unrecognized test peer command");
        auto       pending = peer.ScanAsync(1900ms);
        const auto result  = pending.GetResult();
        if (result.error_) {
            throw std::system_error(result.error_, "Test peer discovery failed");
        }
        for (const auto& device : result.devices_) {
            std::cout << device.id_ << '\t' << device.port_ << '\n';
        }
        std::cout << "END" << std::endl;
    }
}

}  // namespace

/**
 * @brief Run local checks and optionally run the live multicast integration checks.
 * @param argc Argument count.
 * @param argv Command line arguments, including optional --network or --peer NAME.
 * @return Zero on success, one when a check fails.
 */
int main(int argc, char** argv) {
    try {
#ifdef _WIN32
        // Numeric address formatting in the wire tests uses Winsock.
        WSADATA winsock{};
        Require(WSAStartup(MAKEWORD(2, 2), &winsock) == 0, "Could not start Winsock");
#endif
        if (argc == 3 && std::string_view(argv[1]) == "--peer") {
            RunPeer(argv[2]);
        } else {
            TestWire();
            TestInputs();
            if (argc == 2 && std::string_view(argv[1]) == "--network") {
                TestNetwork();
                std::cout << "LanHello multicast integration checks passed\n";
            }
        }
#ifdef _WIN32
        WSACleanup();
#endif
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
