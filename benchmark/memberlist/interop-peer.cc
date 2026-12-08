/**
 * @file interop-peer.cc
 * @brief Standalone C++ peer for testing interoperability with upstream memberlist.
 */

#include <memberlist/memberlist.h>

#include <charconv>
#include <iostream>
#include <string_view>
#include <thread>

namespace {

namespace Gossip = XOS::Memberlist;
using namespace std::chrono_literals;

/**
 * @brief Converts a test message into bytes.
 * @param text ASCII payload.
 * @param repetitions Number of times to append the source.
 * @return Expected wire payload.
 */
Gossip::Bytes Payload(std::string_view text, unsigned repetitions = 1) {
    Gossip::Bytes bytes;
    for (unsigned index = 0; index < repetitions; ++index) {
        bytes.insert(bytes.end(), text.begin(), text.end());
    }
    return bytes;
}

/**
 * @brief Waits for application messages and a membership departure.
 * @param node Running server.
 * @return Zero on expected events or a test failure code.
 */
int Serve(Gossip::Memberlist& node) {
    std::cout << node.LocalNode().address_.ToString() << std::endl;
    const auto udp           = Payload("memberlist UDP payload");
    const auto tcp           = Payload("memberlist TCP payload", 400);
    bool       receivedUdp   = false;
    bool       receivedTcp   = false;
    bool       receivedLeave = false;
    const auto deadline      = Gossip::Clock::now() + 8s;
    do {
        for (const auto& event : node.DrainEvents()) {
            if (event.kind_ == Gossip::EventKind::MESSAGE) {
                receivedUdp |= event.payload_ == udp;
                receivedTcp |= event.payload_ == tcp;
            } else if (event.kind_ == Gossip::EventKind::LEAVE && event.node_.name_ == "client") {
                receivedLeave = true;
            }
        }
        if (receivedUdp && receivedTcp && receivedLeave) {
            std::cout << "OK\n";
            return 0;
        }
        std::this_thread::sleep_for(5ms);
    } while (Gossip::Clock::now() < deadline);
    std::cerr << "C++ server did not observe UDP, TCP and leave: " << receivedUdp << receivedTcp
              << receivedLeave << '\n';
    return 1;
}

/**
 * @brief Joins, probes and sends each application message to the Go peer.
 * @param node Running client.
 * @param seed Host and port of the Go server.
 * @return Zero on successful interoperability.
 */
int JoinAndSend(Gossip::Memberlist& node, std::string_view seed) {
    const auto joined = node.Join(seed, 2s);
    if (!joined || joined.joined_ != 1) {
        std::cerr << "C++ join: " << joined.error_.message() << '\n';
        return 1;
    }

    for (const auto& peer : node.Members()) {
        if (peer.name_ != "server") {
            continue;
        }
        const auto ping = node.Ping(peer.address_, peer.name_, 1s);
        const auto udp  = node.SendBestEffort(peer.address_, Payload("memberlist UDP payload"));
        const auto tcp =
            node.SendReliable(peer.address_, Payload("memberlist TCP payload", 400), 2s);
        const auto leave = node.Leave(3s);
        if (!ping || ping.payload_ != Payload("go-ack") || udp || !tcp || !leave) {
            std::cerr << "C++ ping/UDP/TCP/leave: " << ping.error_.message() << " / "
                      << udp.message() << " / " << tcp.error_.message() << " / "
                      << leave.error_.message() << '\n';
            return 1;
        }
        std::cout << "OK\n";
        return 0;
    }
    std::cerr << "Go node missing from C++ membership\n";
    return 1;
}

}

/**
 * @brief Runs one side of the Go/C++ protocol test.
 * @param argc Number of arguments.
 * @param argv Role, protocol number, authentication setting, and optional seed.
 * @return Zero on success.
 */
int main(int argc, char** argv) {
    if (argc < 4) {
        return 2;
    }
    const std::string_view role(argv[1]);
    const std::string_view protocol(argv[2]);
    unsigned               version = 0;
    const auto             parsed =
        std::from_chars(protocol.data(), protocol.data() + protocol.size(), version);
    if (parsed.ec != std::errc{} || parsed.ptr != protocol.data() + protocol.size() ||
        version < 1 || version > 5) {
        return 2;
    }
    auto config              = Gossip::Config::DefaultLocalConfig(role);
    config.bind_.port_       = 0;
    config.label_            = "memberlist-interop";
    config.protocol_version_ = static_cast<std::uint8_t>(version);
    config.ack_payload_      = Payload("cpp-ack");
    if (std::string_view(argv[3]) == "encrypted") {
        config.keys_ = {Gossip::Bytes(32, 0x71)};
    }
    std::error_code error;
    auto            node = Gossip::Memberlist::Create(config, error);
    if (!node || (error = node->Start())) {
        std::cerr << error.message() << '\n';
        return 1;
    }
    if (role == "server") {
        return Serve(*node);
    }
    return role == "client" && argc == 5 ? JoinAndSend(*node, argv[4]) : 2;
}
