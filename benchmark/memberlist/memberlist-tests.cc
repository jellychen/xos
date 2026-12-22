/**
 * @file memberlist-tests.cc
 * @brief Verifies native and host-driven membership, I/O, and operation deadlines.
 */

#if defined(_WIN32) && !defined(__CYGWIN__)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include "../../components/memberlist/backend/worker-io.h"
#endif

#include <memberlist/memberlist.h>
#include "../../components/memberlist/aes-gcm.h"
#include "../../components/memberlist/wire.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdlib>
#include <iostream>
#include <map>
#include <source_location>
#include <thread>
#include <utility>

namespace {

namespace Gossip = XOS::Memberlist;
using namespace std::chrono_literals;

/**
 * @brief Fails the test with the assertion location if a result is false.
 * @param value Boolean condition or result with a boolean conversion.
 * @param from Location of the check, populated by the compiler.
 */
template <typename Value>
void Check(const Value& value, const std::source_location& from = std::source_location::current()) {
    if (!static_cast<bool>(value)) {
        std::cerr << from.file_name() << ':' << from.line() << ": check failed\n";
        std::exit(1);
    }
}

/**
 * @brief Owns transport events and the peer endpoints of virtual streams.
 */
struct MemoryNetwork {
    /**
     * @brief Each virtual endpoint has an inbox and one endpoint may drop UDP.
     */
    std::map<std::string, std::vector<Gossip::Packet>> inboxes_;
    std::string                                        drop_udp_from_;

    /**
     * @brief First polling thread observed by this test adapter, or zero before polling.
     */
    std::atomic<std::size_t> poll_thread_{0};

    /**
     * @brief Outbound origin and inbound destination for each stream.
     */
    std::map<Gossip::StreamId, std::pair<Gossip::Address, Gossip::Address>> streams_;
    Gossip::StreamId                                                        next_ = 1;
};

/**
 * @brief Delivers datagrams and fragmented stream messages between virtual hosts.
 */
class MemoryTransport final : public Gossip::Transport {
public:

    /**
     * @brief Registers a virtual endpoint.
     * @param network Shared simulator owned by the test.
     * @param address Endpoint unique within the simulator.
     */
    MemoryTransport(MemoryNetwork& network, const Gossip::Address& address)
        : network_(network), local_(address) {
        network_.inboxes_.try_emplace(local_.ToString());
    }

    /**
     * @brief Removes the endpoint and its pending inbox.
     */
    ~MemoryTransport() override {
        network_.inboxes_.erase(local_.ToString());
    }

    /**
     * @brief Reports the address this endpoint advertises.
     * @return Virtual endpoint.
     */
    [[nodiscard]] Gossip::Address LocalAddress() const override {
        return local_;
    }

    /**
     * @brief Enqueues a virtual datagram for the destination.
     * @param destination Peer endpoint.
     * @param bytes Datagram payload.
     * @return Zero, even if the simulated datagram was lost.
     */
    [[nodiscard]] std::error_code Send(
        const Gossip::Address&        destination,
        std::span<const std::uint8_t> bytes) override {
        auto found = network_.inboxes_.find(destination.ToString());
        if (found != network_.inboxes_.end() && local_.ToString() != network_.drop_udp_from_) {
            found->second.push_back(
                {Gossip::PacketKind::DATAGRAM,
                 local_,
                 0,
                 Gossip::Bytes(bytes.begin(), bytes.end())});
        }
        return {};
    }

    /**
     * @brief Declares a connected stream with an initial write.
     * @param destination Virtual peer.
     * @param bytes Initial request.
     * @param deadline Logical deadline handled by the engine.
     * @param error Output simulated connection error.
     * @return Simulated stream handle.
     */
    [[nodiscard]] Gossip::StreamId Dial(
        const Gossip::Address&    destination,
        Gossip::Bytes&&           bytes,
        Gossip::Clock::time_point deadline,
        std::error_code&          error) override {
        static_cast<void>(deadline);
        if (!network_.inboxes_.contains(destination.ToString())) {
            error = std::make_error_code(std::errc::connection_refused);
            return 0;
        }
        error.clear();
        const auto id = network_.next_++;
        network_.streams_.emplace(id, std::make_pair(local_, destination));
        Write(destination, id, bytes);
        return id;
    }

    /**
     * @brief Sends a stream response back to the initiator.
     * @param stream Active stream identifier.
     * @param bytes Complete response.
     * @return True when the initiator is still connected.
     */
    [[nodiscard]] bool Reply(Gossip::StreamId stream, Gossip::Bytes&& bytes) override {
        auto found = network_.streams_.find(stream);
        if (found == network_.streams_.end()) {
            return false;
        }
        Write(found->second.first, stream, bytes);
        return true;
    }

    /**
     * @brief Closes the virtual stream.
     * @param stream Stream identifier.
     */
    void Close(Gossip::StreamId stream) override {
        network_.streams_.erase(stream);
    }

    /**
     * @brief Delivers waiting virtual packets in order.
     * @param now Current time, unused by simulated I/O.
     * @return Pending transport events.
     */
    [[nodiscard]] std::vector<Gossip::Packet> Poll(Gossip::Clock::time_point now) override {
        static_cast<void>(now);
#if !defined(__EMSCRIPTEN__) && !defined(__wasi__)
        const auto id = std::hash<std::thread::id>{}(std::this_thread::get_id());
        network_.poll_thread_.store(id == 0 ? 1 : id, std::memory_order_release);
#endif
        return std::exchange(network_.inboxes_.at(local_.ToString()), {});
    }

private:

    /**
     * @brief Emits two fragments, forcing the receiver to assemble them.
     * @param destination Remote endpoint.
     * @param stream Stream receiving the remote bytes.
     * @param bytes Complete message.
     */
    void
    Write(const Gossip::Address& destination, Gossip::StreamId stream, const Gossip::Bytes& bytes) {
        auto& outbox = network_.inboxes_.at(destination.ToString());
        if (!bytes.empty()) {
            outbox.push_back({Gossip::PacketKind::DATA, local_, stream, {bytes.front()}});
            if (bytes.size() > 1) {
                outbox.push_back(
                    {Gossip::PacketKind::DATA,
                     local_,
                     stream,
                     Gossip::Bytes(bytes.begin() + 1, bytes.end())});
            }
        }
        network_.inboxes_.at(local_.ToString())
            .push_back({Gossip::PacketKind::WRITTEN, destination, stream, {}});
    }

    /**
     * @brief Simulator and local endpoint used for routing.
     */
    MemoryNetwork&  network_;
    Gossip::Address local_;
};

/**
 * @brief Drives a group of nodes until a condition is met.
 * @param nodes Nodes to service while checking the condition.
 * @param condition Check evaluated after each poll iteration.
 * @param timeout Maximum wall clock to wait.
 */
template <typename Condition>
void PollUntil(
    std::span<Gossip::Memberlist* const> nodes,
    const Condition&                     condition,
    std::chrono::milliseconds            timeout = 3s) {
    const auto end = Gossip::Clock::now() + timeout;
    do {
        for (auto* node : nodes) {
            node->Poll();
        }
        if (condition()) {
            return;
        }
#if !defined(__EMSCRIPTEN__) && !defined(__wasi__)
        std::this_thread::sleep_for(2ms);
#endif
    } while (Gossip::Clock::now() < end);
    Check(false);
}

/**
 * @brief Creates a loopback-oriented test configuration with short protocol times.
 * @param name Unique peer name.
 * @return Settings suitable for native or injected transport.
 */
Gossip::Config TestConfig(std::string_view name) {
    auto config                      = Gossip::Config::DefaultLocalConfig(name);
    config.bind_.port_               = 0;
    config.probe_interval_           = 120ms;
    config.probe_timeout_            = 30ms;
    config.gossip_interval_          = 15ms;
    config.push_pull_interval_       = 15s;
    config.suspicion_multiplier_     = 2;
    config.suspicion_max_multiplier_ = 2;
    config.ack_payload_              = {7, 8, 9};
    config.label_                    = "memberlist-tests";
    config.protocol_version_         = 5;
    return config;
}

/**
 * @brief Determines whether a node's pending events include a requested message.
 * @param node Receiving node.
 * @param expected Expected application bytes.
 * @return True when a matching message is drained.
 */
bool Received(Gossip::Memberlist& node, const Gossip::Bytes& expected) {
    return std::ranges::any_of(node.DrainEvents(), [&](const auto& event) {
        return event.kind_ == Gossip::EventKind::MESSAGE && event.payload_ == expected;
    });
}

/**
 * @brief Verifies an independent AES-GCM known-answer vector and authenticated legacy framing.
 */
void TestEncryption() {
    // NIST GCM AES-128 case with 16 zero plaintext bytes and a 96-bit zero nonce.
    const std::array<std::uint8_t, 16> key{};
    const std::array<std::uint8_t, 12> nonce{};
    const Gossip::Bytes                plaintext(16, 0);
    const Gossip::Bytes                expected{
        0x03, 0x88, 0xda, 0xce, 0x60, 0xb6, 0xa3, 0x92, 0xf3, 0x28, 0xc2,
        0xb9, 0x71, 0xb2, 0xfe, 0x78, 0xab, 0x6e, 0x47, 0xd4, 0x2c, 0xec,
        0x13, 0xbd, 0xf5, 0x3a, 0x67, 0xb2, 0x12, 0x57, 0xbd, 0xdf,
    };
    const auto sealed = Gossip::Detail::Seal(key, nonce, plaintext, {});
    Check(sealed && *sealed == expected);
    Check(Gossip::Detail::Open(key, nonce, expected, {}) == plaintext);
    const std::array<std::uint8_t, 1> tamperedAad{1};
    Check(!Gossip::Detail::Open(key, nonce, expected, tamperedAad));

    // Protocol v1 adds padding and uses a fixed port across cluster members.
    auto config              = TestConfig("legacy");
    config.protocol_version_ = 1;
    config.keys_             = {Gossip::Bytes(24, 0x57)};
    config.random_bytes_     = [](auto output) {
        std::ranges::fill(output, 0x19);
        return true;
    };
    Gossip::Detail::WireMessage message{};
    message.type_  = Gossip::Detail::MessageType::USER;
    message.bytes_ = {1, 34, 60, 7};
    auto wrapped = Gossip::Detail::Wrap(Gossip::Detail::Encode(message, true), config, true, false);
    Gossip::Detail::ParseError status;
    Check(Gossip::Detail::Unwrap(wrapped, config, true, false, status).bytes_ == message.bytes_);
    Check(status == Gossip::Detail::ParseError::NONE);
    wrapped.back() ^= 1;
    static_cast<void>(Gossip::Detail::Unwrap(wrapped, config, true, false, status));
    Check(status == Gossip::Detail::ParseError::INVALID);
}

/**
 * @brief Verifies parsing, multiple seeds, fragmented streams, labels and push/pull state.
 */
void TestVirtualTransport() {
    std::error_code error;
    MemoryNetwork   network;
    auto            config   = TestConfig("alpha");
    config.local_state_      = Gossip::Bytes(5000, 0xb1);
    const auto firstAddress  = Gossip::Address::Parse("10.1.0.1", 7946);
    const auto secondAddress = Gossip::Address::Parse("::1", 7947);
    const auto badAddress    = Gossip::Address::Parse("::ffff:127.0.0.1", 9999);
    Check(badAddress == Gossip::Address::Parse("127.0.0.1", 9999));
    Check(Gossip::Address::Parse("1:::3", 0).size_ == 0);

    auto first = Gossip::Memberlist::Create(
        config, std::make_unique<MemoryTransport>(network, firstAddress), error);
    Check(first && !error);
    config.name_ = "beta";
    config.local_state_.clear();
    auto second = Gossip::Memberlist::Create(
        config, std::make_unique<MemoryTransport>(network, secondAddress), error);
    Check(second && !error);

    const std::array seeds{badAddress, firstAddress};
    const std::array nodes{first.get(), second.get()};
    auto             join = second->JoinAsync(seeds, 500ms);
    Check(join.wait_for(0ms) != std::future_status::ready);
    PollUntil(nodes, [&] { return join.wait_for(0ms) == std::future_status::ready; });
    const auto joined = join.get();
    Check(joined && joined.joined_ == 1);
    Check(first->NumMembers() == 2 && second->NumMembers() == 2);
    Check(std::ranges::any_of(second->DrainEvents(), [](const auto& event) {
        return event.kind_ == Gossip::EventKind::REMOTE_STATE && event.joining_ &&
               event.payload_ == Gossip::Bytes(5000, 0xb1);
    }));

    auto ping = first->PingAsync(secondAddress, "beta", 500ms);
    PollUntil(nodes, [&] { return ping.wait_for(0ms) == std::future_status::ready; });
    const auto pong = ping.get();
    Check(pong && pong.payload_ == config.ack_payload_);
    // Callback dispatch uses the caller's poll and permits a reentrant member query.
    bool called = false;
    first->PingAsync(secondAddress, "beta", [&](Gossip::Result result) {
        Check(result && first->NumMembers() == 2);
        called = true;
    });
    PollUntil(nodes, [&] { return called; });

    const Gossip::Bytes payload(8192, 0x39);
    auto                send = second->SendReliableAsync(firstAddress, payload, 500ms);
    PollUntil(nodes, [&] { return send.wait_for(0ms) == std::future_status::ready; });
    Check(send.get());
    Check(Received(*first, payload));

    const auto metadata = Gossip::Bytes{4, 1, 2};
    auto       update   = second->UpdateNodeAsync(metadata, 1s);
    PollUntil(nodes, [&] { return update.wait_for(0ms) == std::future_status::ready; });
    Check(update.get());
    PollUntil(nodes, [&] {
        return std::ranges::any_of(first->Members(), [&](const auto& node) {
            return node.name_ == "beta" && node.metadata_ == metadata;
        });
    });

    // A label mismatch must be rejected, even if the stream is otherwise valid.
    config.name_            = "gamma";
    config.label_           = "different-cluster";
    const auto thirdAddress = Gossip::Address::Parse("10.1.0.3", 7946);
    auto       third        = Gossip::Memberlist::Create(
        config, std::make_unique<MemoryTransport>(network, thirdAddress), error);
    Check(third && !error);
    auto             rejected = third->JoinAsync(firstAddress, "alpha", 120ms);
    const std::array all{first.get(), second.get(), third.get()};
    PollUntil(all, [&] { return rejected.wait_for(0ms) == std::future_status::ready; });
    Check(!rejected.get() && third->NumMembers() == 1);

    // Cancellation resolves in-flight promises even if a virtual peer never responds.
    auto cancelled         = third->PingAsync(firstAddress, "alpha", 3s);
    bool callbackCancelled = false;
    third->PingAsync(firstAddress, "alpha", [&](Gossip::Result result) {
        callbackCancelled = result.error_ == std::errc::operation_canceled;
    });
    third->Shutdown();
    Check(cancelled.get().error_ == std::errc::operation_canceled);
    Check(callbackCancelled);

    auto leave = second->LeaveAsync(1s);
    PollUntil(nodes, [&] {
        return leave.wait_for(0ms) == std::future_status::ready && first->NumMembers() == 1;
    });
    Check(leave.get());
}

/**
 * @brief Verifies that setup stays idle and explicit background registration shares one thread.
 */
void TestSharedWorker() {
#if !defined(__EMSCRIPTEN__) && !defined(__wasi__)
    std::error_code error;
    MemoryNetwork   firstNetwork;
    MemoryNetwork   secondNetwork;
    const auto      firstAddress  = Gossip::Address::Parse("127.0.0.1", 23451);
    const auto      secondAddress = Gossip::Address::Parse("127.0.0.1", 23452);
    auto            first         = Gossip::Memberlist::Create(
        TestConfig("first-worker"),
        std::make_unique<MemoryTransport>(firstNetwork, firstAddress),
        error);
    auto second = Gossip::Memberlist::Create(
        TestConfig("second-worker"),
        std::make_unique<MemoryTransport>(secondNetwork, secondAddress),
        error);
    Check(first && second);
    Check(firstNetwork.poll_thread_ == 0 && secondNetwork.poll_thread_ == 0);
    Check(!first->Start() && !second->Start());
    PollUntil(
        {}, [&] { return firstNetwork.poll_thread_ != 0 && secondNetwork.poll_thread_ != 0; });
    Check(firstNetwork.poll_thread_ == secondNetwork.poll_thread_);
    first->Shutdown();
    second->Shutdown();
#endif
}

void TestResolver() {
    std::error_code error;
    Check(Gossip::Resolve({}, 7946, error).empty());
    Check(error == std::errc::invalid_argument);
    Check(Gossip::Resolve(std::string_view("127.0.0.1\0suffix", 16), 7946, error).empty());
    Check(error == std::errc::invalid_argument);
    const auto addresses = Gossip::Resolve("::ffff:127.0.0.1", 7946, error);
    Check(!error && addresses.size() == 1);
    Check(addresses.front() == Gossip::Address::Parse("127.0.0.1", 7946));
}

#if defined(_WIN32) && !defined(__CYGWIN__)
void TestWindowsSockets() {
    if (Gossip::IsCurrentSystemSupported() == XOS::SystemSupport::UNSUPPORTED) {
        return;
    }
    std::error_code error;
    auto transport = Gossip::CreateNativeTransport(
        Gossip::Address::Parse("127.0.0.1", 0), {}, 1s, error);
    Check(transport && !error);
    std::vector<Gossip::Detail::WaitHandle> handles;
    Check(Gossip::Detail::CollectWaitHandles(*transport, handles));
    Check(!handles.empty());
    for (const auto& handle : handles) {
        DWORD flags = 0;
        Check(GetHandleInformation(reinterpret_cast<HANDLE>(handle.first), &flags));
        Check((flags & HANDLE_FLAG_INHERIT) == 0);
    }
    auto duplicate = Gossip::CreateNativeTransport(transport->LocalAddress(), {}, 1s, error);
    Check(!duplicate && error);
}
#endif

/**
 * @brief Verifies the no-thread convenience factory and graceful close path.
 */
void TestOpen() {
    auto node = Gossip::Memberlist::Open("simple-open", {}, 0);
    if (Gossip::IsCurrentSystemSupported() == XOS::SystemSupport::UNSUPPORTED) {
        Check(!node && node.error_ == std::errc::operation_not_supported);

        /*
         * Neither overload may invoke the host resolver or create a worker
         * when the target has no built-in socket transport.
         */
        std::error_code error;
        Check(!Gossip::Memberlist::Create("unsupported", error));
        Check(error == std::errc::operation_not_supported);
        Check(Gossip::Resolve("seed.invalid", 7946, error).empty());
        Check(error == std::errc::operation_not_supported);
        Check(Gossip::Resolve("127.0.0.1", 7946, error).size() == 1 && !error);
        return;
    }
    Check(node && node->NumMembers() == 1 && node->LocalNode().address_.port_ != 0);
    Check(node->Close());
}

/**
 * @brief Verifies native socket readiness, blocking calls and background failure detection.
 * @param host Loopback literal to bind.
 */
void TestNative(std::string_view host) {
    std::error_code error;
    auto            config = TestConfig("native-alpha");
    config.bind_           = Gossip::Address::Parse(host, 0);
    auto first             = Gossip::Memberlist::Create(config, error);
    if (Gossip::IsCurrentSystemSupported() == XOS::SystemSupport::UNSUPPORTED) {
        Check(!first && error == std::errc::operation_not_supported);
        return;
    }
    Check(first && !error);
    Check(!first->Start());

    config.name_ = "native-beta";
    auto second  = Gossip::Memberlist::Create(config, error);
    Check(second && !error);
    const auto       alpha = first->LocalNode().address_;
    const std::array seeds{alpha};
    const auto joined = second->Join(seeds, 1s);
    if (!joined) {
        std::cerr << "Loopback join failed on " << host << ": " << joined.error_ << " ("
                  << joined.error_.message() << ")\n";
    }
    Check(joined);
    Check(first->NumMembers() == 2 && second->NumMembers() == 2);
    Check(second->Ping(alpha, "native-alpha", 1s));

    const Gossip::Bytes datagram{1, 2, 3, 4};
    Check(!second->SendBestEffort(alpha, datagram));
    const std::array nodes{first.get(), second.get()};
    PollUntil(nodes, [&] { return Received(*first, datagram); });

    const Gossip::Bytes stream(204800, 0x73);
    Check(second->Send("native-alpha", stream, 1s));
    PollUntil(nodes, [&] { return Received(*first, stream); });
    auto missing = second->SendAsync("unknown-member", stream, 1s);
    Check(missing.get().error_ == std::errc::no_such_device_or_address);
    Check(second->Join("127.0.0.1:0").error_ == std::errc::invalid_argument);

    // Replacing a keyring with an invalid key must leave its current configuration usable.
    const std::array invalidKeys{Gossip::Bytes(3, 0)};
    Check(second->SetKeys(invalidKeys) == std::errc::invalid_argument);

    // Abrupt shutdown leaves the other member to probe and declare it dead.
    second->Shutdown();
    PollUntil(std::span(nodes).first(1), [&] { return first->NumMembers() == 1; });
    Check(std::ranges::any_of(first->DrainEvents(), [](const auto& event) {
        return event.kind_ == Gossip::EventKind::LEAVE && event.node_.name_ == "native-beta" &&
               event.node_.state_ == Gossip::State::DEAD;
    }));
}

}

/**
 * @brief Executes the module verification suite.
 * @return Zero when all checks pass.
 */
int main() {
    const auto support = Gossip::IsCurrentSystemSupported();
    Check(support == XOS::SystemSupport::SUPPORTED || support == XOS::SystemSupport::UNSUPPORTED);
    std::cout << "Native UDP/TCP "
              << (support == XOS::SystemSupport::SUPPORTED ? "SUPPORTED" : "UNSUPPORTED") << '\n';
    TestEncryption();
    TestVirtualTransport();
    TestSharedWorker();
    TestResolver();
#if defined(_WIN32) && !defined(__CYGWIN__)
    TestWindowsSockets();
#endif
    TestOpen();
    TestNative("127.0.0.1");
    TestNative("::1");
    std::cout << "memberlist tests passed\n";
    return 0;
}
