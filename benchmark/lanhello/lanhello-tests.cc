/**
 * @file lanhello-tests.cc
 * @brief Exercises DNS-SD packet handling and the public discovery API.
 */

#include <lanhello/browse-cache.h>
#include <lanhello/dns-wire.h>
#include <lanhello/lanhello.h>
#include <lanhello/network-error.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <iostream>
#include <memory>
#include <random>
#include <stdexcept>
#include <system_error>
#include <thread>
#include <utility>

#ifndef XOS_LANHELLO_WINSOCK
#include <arpa/inet.h>
#endif

#if defined(__APPLE__)
#include <TargetConditionals.h>
#if TARGET_OS_OSX
#include <mach/mach.h>
#endif
#elif defined(__linux__)
#include <dirent.h>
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
 * @brief Collect the devices delivered by a single response for the wire tests.
 * @param response Complete DNS datagram.
 * @param scope Receiver-local IPv6 zone.
 * @return Devices usable immediately after receiving the response.
 */
std::vector<Device> Decode(std::string_view response, unsigned scope) {
    Detail::BrowseCache cache;
    const auto          now = Detail::BrowseCache::Clock::now();
    cache.Accept(response, scope, "fixture", now);
    return cache.Devices(now, {});
}

/**
 * @brief Split a generated, uncompressed four-record answer into single-record responses.
 * @param response DNS answer returned by MakeAnswer.
 * @return Separate PTR, SRV, TXT and address response packets.
 */
std::array<std::string, 4> SplitAnswer(std::string_view response) {
    std::array<std::string, 4> packets;
    std::size_t                cursor = 12;
    for (auto& packet : packets) {
        const auto first = cursor;
        while (const auto length = static_cast<unsigned char>(response.at(cursor++))) {
            cursor += length;
        }
        const auto high = static_cast<unsigned char>(response.at(cursor + 8));
        const auto low  = static_cast<unsigned char>(response.at(cursor + 9));
        cursor += 10 + (high << 8) + low;
        packet     = std::string(response.substr(0, 12));
        packet[11] = 0;
        packet.append(response.substr(first, cursor - first));
    }
    Require(cursor == response.size(), "The test bundle must have exactly four records");
    return packets;
}

/**
 * @brief Check separate record packets, sender isolation, expiry and clean withdrawals.
 * @param service Endpoint used by the fixture.
 * @param link IPv4 interface used to generate the response.
 */
void TestSplitResponse(const Device& service, const Detail::Interface& link) {
    const auto          packets = SplitAnswer(Detail::MakeAnswer(service, link, false));
    const auto          goodbye = SplitAnswer(Detail::MakeAnswer(service, link, true));
    Detail::BrowseCache cache;
    const auto          now = Detail::BrowseCache::Clock::now();
    cache.Accept(packets[2], 0, "sender", now);
    cache.Accept(packets[0], 0, "sender", now);
    Require(cache.Devices(now, {}).empty(), "PTR and TXT do not specify an endpoint");
    const auto resolve = cache.Questions(now, {});
    Require(
        resolve.size() == 2 && Detail::WantsAnswer(resolve.front(), service),
        "A missing SRV should trigger a service resolution question");
    Require(cache.Questions(now, {}).empty(), "Resolution questions should be rate-limited");

    cache.Accept(packets[1], 0, "sender", now);
    cache.Accept(packets[3], 0, "other sender", now);
    Require(cache.Devices(now, {}).empty(), "Unrelated senders must not supply the address");
    Require(
        cache.Questions(now, {}).size() == 2,
        "A missing address should trigger A and AAAA queries");
    cache.Accept(packets[3], 0, "sender", now);
    const auto peers = cache.Devices(now, {});
    Require(
        peers.size() == 1 && peers.front().id_ == service.id_ &&
            peers.front().name_ == service.name_ && peers.front().port_ == service.port_,
        "Split responses should resolve the original service");
    Require(cache.Devices(now + 120s, {}).empty(), "Expired resource records must stop resolving");

    cache.Accept(goodbye[0], 0, "sender", now + 2s);
    Require(
        cache.Devices(now + 2500ms, {}).size() == 1,
        "A withdrawal should leave time for a refresh");
    Require(cache.Devices(now + 3s, {}).empty(), "A PTR-only withdrawal must retire the device");
    cache.Accept(packets[0], 0, "sender", now + 4s);
    cache.Accept(goodbye[3], 0, "sender", now + 5s);
    Require(
        cache.Devices(now + 6s, {}).empty(), "An address-only withdrawal must retire the endpoint");
}

/**
 * @brief Check that a replacement SRV resolves its new host before the old record expires.
 * @param service Endpoint used by the fixture.
 * @param link IPv4 interface used to generate the response.
 */
void TestEndpointChange(const Device& service, const Detail::Interface& link) {
    const auto original    = Detail::MakeAnswer(service, link, false);
    auto       replacement = SplitAnswer(original)[1];
    const auto hostOffset  = replacement.find("lanhello-" + service.id_);
    Require(hostOffset != replacement.npos, "Expected the original target name in SRV data");
    replacement[hostOffset] = 'r';

    Detail::BrowseCache cache;
    const auto          now = Detail::BrowseCache::Clock::now();
    cache.Accept(original, 0, "sender", now);
    cache.Accept(replacement, 0, "sender", now + 100ms);
    const auto questions = cache.Questions(now + 150ms, {});
    const auto expected =
        Detail::MakeQuery("ranhello-" + service.id_ + ".local", Detail::DnsType::A);
    Require(
        std::find(questions.begin(), questions.end(), expected) != questions.end(),
        "A replacement SRV must resolve its new target while the old record is cached");
}

/**
 * @brief Verify the expanded wire limit independently of escaped display length.
 * @param fixture Single uncompressed SRV response with a valid service owner.
 */
void TestLongTarget(std::string_view fixture) {
    std::size_t lengthOffset = 12;
    while (const auto length = static_cast<unsigned char>(fixture.at(lengthOffset++))) {
        lengthOffset += length;
    }
    lengthOffset += 8;

    std::string target;
    for (int label = 0; label < 3; ++label) {
        for (int character = 0; character < 63; ++character) {
            target.append("\\.");
        }
        target.push_back('.');
    }
    target.append(55, 'x').append(".local");
    const auto makeResponse = [&](std::string_view name) {
        const auto question        = Detail::MakeQuery(name, Detail::DnsType::A);
        const auto encoded         = std::string_view(question).substr(12, question.size() - 16);
        const auto size            = encoded.size() + 6;
        auto       response        = std::string(fixture.substr(0, lengthOffset + 8));
        response[lengthOffset]     = static_cast<char>(size >> 8);
        response[lengthOffset + 1] = static_cast<char>(size & 0xff);
        response.append(encoded);
        return response;
    };
    const auto decoded = Detail::ReadResponse(makeResponse(target), 0);
    Require(
        decoded.size() == 1 && decoded.front().value_ == target,
        "A 255-byte DNS name must survive escaping and decoding");
    target.insert(target.size() - 6, 1, 'x');
    Require(
        Detail::ReadResponse(makeResponse(target), 0).empty(),
        "A 256-byte DNS name must be discarded");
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
    const auto answer = Detail::MakeAnswer(service, link, false);
    TestLongTarget(SplitAnswer(answer)[1]);
    const auto decoded = Decode(answer, 0);
    Require(
        decoded.size() == 1 && decoded.front().id_ == service.id_ &&
            decoded.front().name_ == service.name_ && decoded.front().port_ == service.port_ &&
            decoded.front().addresses_ == std::vector<std::string>{"192.0.2.9"},
        "Expected the complete IPv4 endpoint");
    for (std::size_t end = 0; end < answer.size(); ++end) {
        Require(
            Decode(std::string_view(answer).substr(0, end), 0).empty(),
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
    const auto dottedDevices = Decode(dotted, 0);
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
        const auto responses = Decode(mutated, 0);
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

    TestSplitResponse(service, link);
    TestEndpointChange(service, link);

    sockaddr_in6 ipv6{};
    ipv6.sin6_family           = AF_INET6;
    ipv6.sin6_addr.s6_addr[0]  = 0xfe;
    ipv6.sin6_addr.s6_addr[1]  = 0x80;
    ipv6.sin6_addr.s6_addr[15] = 1;
    std::memcpy(&link.address_, &ipv6, sizeof(ipv6));
    const auto scoped  = Detail::MakeAnswer(service, link, false);
    const auto devices = Decode(scoped, 4);
    Require(
        devices.size() == 1 && devices.front().addresses_ == std::vector<std::string>{"fe80::1%4"},
        "Expected a usable IPv6 scoped address");
    Require(Decode(scoped, 0).empty(), "Unscoped link-local RDATA is unusable");
}

/**
 * @brief Check immediate deadlines, cancellation and failure delivery without network access.
 */
void TestInputs() {
    Require(
        IsCurrentSystemSupported() == XOS::SystemSupport::SUPPORTED && IsSupported(),
        "Native capability queries must agree");
#ifdef XOS_LANHELLO_WINSOCK
    constexpr int kMissing = WSAEOPNOTSUPP;
    constexpr int kDenied  = WSAEACCES;
#else
    constexpr int kMissing = ENOTSUP;
    constexpr int kDenied  = EACCES;
#endif
    Require(
        Detail::NetworkError(kMissing) == std::errc::operation_not_supported &&
            Detail::NetworkError(kDenied) == std::errc::permission_denied,
        "Missing networking support and permission errors must remain distinct");

    std::error_code failure;
    Detail::RecordNetworkFailure(failure, Detail::NetworkError(kMissing));
    Require(failure == std::errc::operation_not_supported, "No address family was available");
    Detail::RecordNetworkFailure(failure, Detail::NetworkError(kDenied));
    Detail::RecordNetworkFailure(failure, Detail::NetworkError(kMissing));
    Require(
        failure == std::errc::permission_denied,
        "An unsupported family must not hide a working family's permission error");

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
 * @brief Check callback delivery, reentrancy and wake-driven cancellation.
 * @param browser Publishing discovery instance that will scan.
 * @param expected Peer expected on the network.
 */
void TestCallbacks(const Discovery& browser, const Discovery& expected) {
    auto       completion = std::make_shared<std::promise<ScanResult>>();
    auto       result     = completion->get_future();
    const auto caller     = std::this_thread::get_id();
    browser.ScanAsync(
        [completion, caller](ScanResult found) {
            try {
                Require(
                    std::this_thread::get_id() != caller,
                    "Native callbacks must run on the completion thread");
                // A callback is free to block on a new scan without blocking the I/O loop.
                static_cast<void>(Discover(80ms));
                const Discovery fromCallback("Callback publication", 9878);
                Require(
                    !fromCallback.PublicationError(),
                    "A callback must be able to publish and withdraw through the shared loop");
                completion->set_value(std::move(found));
            } catch (...) {
                completion->set_exception(std::current_exception());
            }
        },
        450ms);
    Require(
        result.wait_for(3s) == std::future_status::ready,
        "Callback did not finish after a reentrant scan");
    const auto found = result.get();
    Require(!found.error_ && !found.canceled_, "Callback scan must complete successfully");
    CheckDevice(found.devices_, expected.Id(), 9877);

    auto       canceled       = std::make_shared<std::promise<ScanResult>>();
    auto       canceledResult = canceled->get_future();
    const auto token          = browser.ScanAsync(
        [canceled](ScanResult result) { canceled->set_value(std::move(result)); }, 60s);
    token.Cancel();
    Require(
        canceledResult.wait_for(600ms) == std::future_status::ready,
        "Cancel must wake a callback scan independently of its timeout");
    const auto ended = canceledResult.get();
    Require(
        ended.canceled_ && !ended.error_, "Cancellation must be visible in the callback result");

    unsigned   immediate = 0;
    const auto report    = [&immediate](ScanResult result) {
        if (result.error_ == std::errc::invalid_argument) {
            ++immediate;
        }
    };
    browser.ScanAsync(report, -1ms);
    Require(immediate == 1, "An invalid callback timeout must complete immediately and once");
    const auto invalid = browser.ScanAsync(-1ms).GetResult();
    Require(
        invalid.error_ == std::errc::invalid_argument, "The promise must report the same error");
}

#if (defined(__APPLE__) && TARGET_OS_OSX) || defined(__linux__)
/**
 * @brief Count live threads in the test process.
 * @return Current operating-system thread count.
 */
std::size_t CurrentThreads() {
#if defined(__APPLE__)
    thread_act_array_t     threads = nullptr;
    mach_msg_type_number_t count   = 0;
    Require(
        task_threads(mach_task_self(), &threads, &count) == KERN_SUCCESS,
        "Cannot count the process threads");
    for (mach_msg_type_number_t index = 0; index < count; ++index) {
        mach_port_deallocate(mach_task_self(), threads[index]);
    }
    vm_deallocate(
        mach_task_self(), reinterpret_cast<vm_address_t>(threads), count * sizeof(thread_t));
    return count;
#else
    const std::unique_ptr<DIR, decltype(&closedir)> entries(opendir("/proc/self/task"), &closedir);
    Require(static_cast<bool>(entries), "Cannot count the process threads");
    std::size_t count = 0;
    while (const auto* entry = readdir(entries.get())) {
        if (entry->d_name[0] != '.') {
            ++count;
        }
    }
    return count;
#endif
}
#endif

/**
 * @brief Validate that adding publications reuses an existing native I/O thread.
 * @param first Already registered publication.
 */
void TestSharedPublications(const Discovery& first) {
#if (defined(__APPLE__) && TARGET_OS_OSX) || defined(__linux__)
    const auto before = CurrentThreads();
#endif
    std::array<std::unique_ptr<Discovery>, 16> peers;
    for (std::size_t index = 0; index < peers.size(); ++index) {
        auto& peer = peers[index];
        peer = std::make_unique<Discovery>("Shared publication", 39000 + static_cast<int>(index));
        Require(!peer->PublicationError(), "A shared advertisement failed to start");
    }
#if (defined(__APPLE__) && TARGET_OS_OSX) || defined(__linux__)
    Require(CurrentThreads() <= before, "Adding advertisements must not create any threads");
#endif
    const auto result = first.TryScan(650ms);
    if (result.error_) {
        throw std::system_error(result.error_, "Scan for shared publications");
    }
#if (defined(__APPLE__) && TARGET_OS_OSX) || defined(__linux__)
    Require(CurrentThreads() <= before, "A promise-based scan must not start a callback thread");
#endif
    for (std::size_t index = 0; index < peers.size(); ++index) {
        CheckDevice(result.devices_, peers[index]->Id(), static_cast<std::uint16_t>(39000 + index));
    }
}

/**
 * @brief Exercise mutual discovery, timeout, cancellation and cleanup on live sockets.
 */
void TestNetwork() {
#if (defined(__APPLE__) && TARGET_OS_OSX) || defined(__linux__)
    const auto before = CurrentThreads();
#endif
    const Discovery first("LanHello first", 9876);
#if (defined(__APPLE__) && TARGET_OS_OSX) || defined(__linux__)
    Require(CurrentThreads() == before + 1, "Publication should start only the shared I/O thread");
#endif
    TestSharedPublications(first);
    std::string releasedId;
    {
        const Discovery second("LanHello second", 9877);
        releasedId = second.Id();
        Require(IsSupported(), "Expected a native multicast backend");
        const auto start  = std::chrono::steady_clock::now();
        const auto result = first.TryScan(450ms);
        if (result.error_) {
            throw std::system_error(result.error_, "Native synchronous scan");
        }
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
        for (unsigned attempt = 0; attempt < 24; ++attempt) {
            concurrent.push_back(first.ScanAsync(750ms));
        }
        for (auto& task : concurrent) {
            auto collected = task.GetResult();
            Require(!collected.error_, "Concurrent scans must all complete successfully");
            CheckDevice(collected.devices_, second.Id(), 9877);
        }
        TestCallbacks(first, second);
        Require(
            !first.PublicationError() && !second.PublicationError(),
            "Expected both advertisers to remain healthy");
    }

    auto ready      = first.ScanAsync(0ms);
    auto movedReady = std::move(ready);
    Require(!ready.IsReady(), "Moving an inline result must empty the old task");
    ready = std::move(movedReady);
    Require(
        !movedReady.IsReady() && ready.IsReady() && ready.Get().empty() && !ready.IsReady(),
        "A zero-timeout task must already have an empty single-consumer result");

    auto pending = first.ScanAsync(10s);
    auto moved   = std::move(pending);
    pending.Cancel();
    std::this_thread::sleep_for(120ms);
    Require(!moved.IsReady(), "Canceling a moved-from task must not affect its new owner");
    moved.Cancel();
    const auto cancelTime = std::chrono::steady_clock::now();
    const auto remaining  = moved.GetResult();
    Require(remaining.canceled_ && !remaining.error_, "The promise must report cancellation");
    Require(
        std::chrono::steady_clock::now() - cancelTime < 600ms,
        "Cancellation did not release the async scan promptly");

    const auto beforeDrop = std::chrono::steady_clock::now();
    {
        auto abandoned = first.ScanAsync(10s);
    }
    Require(
        std::chrono::steady_clock::now() - beforeDrop < 600ms,
        "Dropping an async task must cancel without waiting for its deadline");
    Require(
        std::none_of(
            remaining.devices_.begin(),
            remaining.devices_.end(),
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
#ifdef XOS_LANHELLO_WINSOCK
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
#ifdef XOS_LANHELLO_WINSOCK
        WSACleanup();
#endif
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
