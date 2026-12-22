/**
 * @file direct-tests.cc
 * @brief Exercises authenticated QUIC connections and their stream lifecycle.
 */

#include <net-p2p/endpoint.h>

#include <algorithm>
#include <array>
#include <bitset>
#include <chrono>
#include <future>
#include <iostream>
#include <stdexcept>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

namespace {

using namespace XOS::NetP2p;
using namespace std::chrono_literals;

// Protocol names exercise normal negotiation and rejection of unsupported ALPN.
constexpr std::string_view kProtocol        = "xos-net-p2p/test/1";
constexpr std::string_view kInteropProtocol = "xos-net-p2p/interop/1";
constexpr std::string_view kInteropMessage  = "QUIC interop";

/**
 * @brief Fails the executable if an invariant is false.
 * @param condition Result of the invariant check.
 * @param message Diagnostic for a failed check.
 * @throws std::runtime_error If condition is false.
 */
void Check(bool condition, std::string_view message) {
    if (!condition) {
        throw std::runtime_error(std::string(message));
    }
}

/**
 * @brief Drives one or two endpoints until an operation completes.
 * @param endpoint First endpoint to drive.
 * @param other Optional second endpoint on the same event-loop thread.
 * @param operation Returns true on completion.
 * @param description Names the operation if it reaches the deadline.
 * @throws std::runtime_error If the operation reaches the test deadline.
 */
template <typename Operation>
void RunUntil(
    Endpoint&        endpoint,
    Endpoint*        other,
    Operation&&      operation,
    std::string_view description) {
    const auto deadline = std::chrono::steady_clock::now() + 5s;
    while (!operation()) {
        if (std::chrono::steady_clock::now() >= deadline) {
            throw std::runtime_error(std::string(description) + " timed out");
        }
        if (other != nullptr) {
            other->Poll();
        }
        endpoint.Poll(1ms);
    }
}

/**
 * @brief Completes an incoming and outgoing handshake together.
 * @param client Endpoint owning the outgoing connection.
 * @param server Endpoint accepting the incoming connection.
 * @param outgoing Pending outgoing connection.
 * @return The authenticated incoming connection.
 */
Connection AcceptConnection(Endpoint& client, Endpoint& server, Connection& outgoing) {
    std::optional<Connection> incoming;
    RunUntil(
        client,
        &server,
        [&] {
            if (!incoming) {
                incoming = server.Accept();
            }
            const auto remote = outgoing.Handshake();
            const auto local  = incoming ? incoming->Handshake() : Progress::PENDING;
            return remote == Progress::READY && local == Progress::READY;
        },
        "Authenticate both peers");
    return std::move(*incoming);
}

/**
 * @brief Verifies deterministic Ed25519 identity import and hexadecimal encoding.
 */
void TestEndpointId() {
    // RFC 8032 test vector 1 includes the secret seed and expected public ID.
    const auto seed =
        EndpointId::Parse("9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60");
    constexpr std::string_view kPublic =
        "d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a";
    Check(seed.has_value(), "RFC 8032 secret seed did not parse");
    const Endpoint endpoint({"127.0.0.1", 0, {}}, seed->bytes_);
    Check(endpoint.Id().ToString() == kPublic, "RFC 8032 public key did not match");
    Check(EndpointId::Parse(kPublic) == endpoint.Id(), "Endpoint ID did not round trip");
    Check(!EndpointId::Parse("not a key"), "Malformed endpoint ID was accepted");
}

/**
 * @brief Verifies simultaneous bidirectional and unidirectional flow on one connection.
 * @param ip Numeric loopback address to bind and connect.
 */
void TestDirect(std::string_view ip) {
    Endpoint server({
        std::string(ip), 0, {"unrelated", std::string(kProtocol)}
    });
    Endpoint client({std::string(ip), 0, {}});
    auto     outgoing = client.Connect(server.Id(), ip, server.LocalPort(), kProtocol);
    auto     incoming = AcceptConnection(client, server, outgoing);
    Check(outgoing.PeerId() == server.Id(), "Client did not authenticate responder");
    Check(incoming.PeerId() == client.Id(), "Server did not authenticate initiator");
    Check(
        outgoing.Protocol() == kProtocol && incoming.Protocol() == kProtocol,
        "Both endpoints must select the requested ALPN");

    auto bidi = outgoing.OpenStream();
    auto uni  = incoming.OpenStream(true);
    Check(bidi && uni, "Could not open the initial streams");
    const std::array byte{std::byte{0x4e}};
    std::size_t      count = 0;
    Check(uni->Write(byte, count) == Progress::READY && count == byte.size(), "Cannot write uni");
    uni->Finish();

    // The large write exercises stream backpressure while the peer drains the receive window.
    std::vector<std::byte> payload(2 * 1024 * 1024);
    for (std::size_t i = 0; i < payload.size(); ++i) {
        payload[i] = static_cast<std::byte>(i % 251);
    }
    std::size_t                  sent     = 0;
    std::size_t                  received = 0;
    std::optional<Stream>        remoteBidi;
    std::optional<Stream>        remoteUni;
    bool                         bidiFin = false;
    bool                         uniFin  = false;
    std::array<std::byte, 32768> buffer{};
    RunUntil(
        client,
        &server,
        [&] {
            if (sent < payload.size()) {
                if (bidi->Write(std::span(payload).subspan(sent), count) == Progress::READY) {
                    sent += count;
                    if (sent == payload.size()) {
                        bidi->Finish();
                    }
                }
            }
            if (!remoteBidi) {
                remoteBidi = incoming.AcceptStream();
            }
            if (!remoteUni) {
                remoteUni = outgoing.AcceptStream();
                if (remoteUni) {
                    Check(remoteUni->Id() == uni->Id(), "Unidirectional stream ID did not match");
                    Check(
                        remoteUni->Read(buffer, count) == Progress::READY && count == byte.size() &&
                            buffer[0] == byte[0],
                        "Unidirectional stream content did not match");
                }
            }
            if (remoteUni && !uniFin) {
                uniFin = remoteUni->Read(buffer, count) == Progress::END_OF_STREAM;
            }
            if (remoteBidi && !bidiFin) {
                const auto progress = remoteBidi->Read(buffer, count);
                Check(count <= payload.size() - received, "Peer received too many bytes");
                Check(
                    std::equal(buffer.begin(), buffer.begin() + count, payload.begin() + received),
                    "Bidirectional payload mismatch");
                received += count;
                bidiFin = progress == Progress::END_OF_STREAM;
            }
            return bidiFin && uniFin;
        },
        "Transfer bidirectional and unidirectional payloads");
    Check(received == payload.size(), "Bidirectional stream FIN preceded the full payload");

    // A peer receiving FIN can still write on the other half of a bidirectional stream.
    Check(
        remoteBidi->Write(byte, count) == Progress::READY && count == byte.size(),
        "Cannot write response after receiving FIN");
    remoteBidi->Finish();
    RunUntil(
        client,
        &server,
        [&] { return bidi->Read(buffer, count) == Progress::READY; },
        "Read response");
    Check(count == byte.size() && buffer[0] == byte[0], "Bidirectional response mismatch");
    RunUntil(
        client,
        &server,
        [&] { return bidi->Read(buffer, count) == Progress::END_OF_STREAM; },
        "Read response FIN");
    // Reset an active send side and distinguish it from an orderly receive-side FIN.
    auto reset = outgoing.OpenStream(true);
    Check(reset.has_value(), "Cannot open stream to reset");
    Check(reset->Write(byte, count) == Progress::READY, "Cannot start reset test stream");
    std::optional<Stream> remoteReset;
    RunUntil(
        client,
        &server,
        [&] {
            if (!remoteReset) {
                remoteReset = incoming.AcceptStream();
            }
            return remoteReset && remoteReset->Read(buffer, count) == Progress::READY;
        },
        "Read before reset");
    reset->Reset(15);
    RunUntil(
        client,
        &server,
        [&] {
            try {
                const auto progress = remoteReset->Read(buffer, count);
                if (progress == Progress::PENDING) {
                    return false;
                }
            } catch (const std::runtime_error&) {
                return true;
            }
            throw std::runtime_error("Stream reset should produce a receive error");
        },
        "Observe remote stream reset");

    RunUntil(
        client,
        &server,
        [&] { return outgoing.Close(12) == Progress::READY; },
        "Close QUIC connection");
}

/**
 * @brief Verifies that an invalid identity or ALPN prevents an authenticated connection.
 * @param wrongKey True when testing the peer pin, false when testing the ALPN.
 */
void TestRejection(bool wrongKey) {
    Endpoint server({"127.0.0.1", 0, {std::string(kProtocol)}});
    Endpoint client({"127.0.0.1", 0, {}});
    auto     outgoing = client.Connect(
        wrongKey ? client.Id() : server.Id(),
        "127.0.0.1",
        server.LocalPort(),
        wrongKey ? kProtocol : "unsupported");
    std::optional<Connection> incoming;
    RunUntil(
        client,
        &server,
        [&] {
            if (!incoming) {
                incoming = server.Accept();
            }
            try {
                static_cast<void>(outgoing.Handshake());
            } catch (const std::runtime_error&) {
                return true;
            }
            Check(!outgoing.PeerId(), "Invalid peer identity or protocol was authenticated");
            return false;
        },
        wrongKey ? "Reject wrong peer key" : "Reject unsupported ALPN");
    Check(!outgoing.PeerId(), "Rejected handshake exposed an authenticated peer");
}

/**
 * @brief Checks that an operation reports cancellation distinctly from timeout.
 * @param operation Operation expected to throw operation_canceled.
 * @throws std::runtime_error If cancellation is not reported.
 */
template <typename Operation>
void CheckCanceled(Operation operation) {
    try {
        operation();
    } catch (const std::system_error& error) {
        Check(error.code() == std::errc::operation_canceled, "Unexpected cancellation error");
        return;
    }
    throw std::runtime_error("Expected operation_canceled");
}

/**
 * @brief Runs synchronous connection and stream operations on separate threads.
 */
void TestSynchronous() {
    constexpr std::size_t  kBodySize = 256 * 1024;
    std::vector<std::byte> message(kBodySize);
    for (std::size_t offset = 0; offset < message.size(); ++offset) {
        message[offset] = static_cast<std::byte>(offset % 251);
    }
    Endpoint   server({"127.0.0.1", 0, {std::string(kProtocol)}});
    const auto id   = server.Id();
    const auto port = server.LocalPort();

    // Each thread owns the event loop for its endpoint, including when a call blocks.
    auto received = std::async(std::launch::async, [server = std::move(server)]() mutable {
        auto connection = server.AcceptFor(3s);
        Check(connection.has_value(), "Synchronous accept timed out");
        auto reader = connection->AcceptStreamFor(3s);
        Check(reader.has_value(), "Synchronous stream accept timed out");
        std::vector<std::byte> bytes;
        Check(
            reader->ReadToEndFor(bytes, kBodySize, 3s) == Progress::END_OF_STREAM,
            "Whole-stream read timed out");
        Check(
            connection->CloseFor(0, 3s) == Progress::READY, "Synchronous graceful close timed out");
        return bytes;
    });

    Endpoint client({"127.0.0.1", 0, {}});
    auto     connection = client.ConnectFor(PeerAddress{id, "127.0.0.1", port}, kProtocol, 3s);
    Check(connection.has_value(), "Synchronous connect timed out");
    auto stream = connection->OpenStreamFor(true, 3s);
    Check(stream.has_value(), "Synchronous open timed out");
    std::size_t written = 0;
    Check(
        stream->WriteAllFor(message, written, 3s) == Progress::READY && written == message.size(),
        "Synchronous write failed");
    stream->Finish();
    RunUntil(
        client,
        nullptr,
        [&] { return received.wait_for(0ms) == std::future_status::ready; },
        "Receive synchronous stream");
    Check(received.get() == message, "Synchronous stream payload mismatch");

    connection->Abort(20);
    connection->Abort();
    CheckCanceled([&] { static_cast<void>(stream->Write(message, written)); });
    Check(written == 0, "Canceled write retained the previous byte count");
    std::array<std::byte, 1> buffer{};
    std::size_t count = 1;
    CheckCanceled([&] { static_cast<void>(stream->Read(buffer, count)); });
    Check(count == 0, "Canceled read retained the previous byte count");
}

/**
 * @brief Checks that whole-stream reads preserve progress and enforce their size limit.
 */
void TestBoundedRead() {
    Endpoint server({"127.0.0.1", 0, {std::string(kProtocol)}});
    Endpoint client({"127.0.0.1", 0, {}});
    auto     outgoing =
        client.Connect(PeerAddress{server.Id(), "127.0.0.1", server.LocalPort()}, kProtocol);
    auto incoming = AcceptConnection(client, server, outgoing);
    auto sender   = outgoing.OpenStream(true);
    Check(sender.has_value(), "Could not open the bounded stream");

    const std::array first{std::byte{1}, std::byte{2}};
    std::size_t      sent = 0;
    Check(
        sender->WriteAllFor(first, sent, 0ms) == Progress::READY && sent == first.size(),
        "Could not write the initial prefix");
    std::optional<Stream> receiver;
    RunUntil(
        client,
        &server,
        [&] {
            receiver = incoming.AcceptStream();
            return receiver.has_value();
        },
        "Accept bounded stream");

    // The peer has sent the prefix but kept its send direction open.
    std::vector<std::byte> body;
    Check(
        receiver->ReadToEndFor(body, 3, 15ms) == Progress::PENDING &&
            body == std::vector<std::byte>(first.begin(), first.end()),
        "Timed-out read did not retain the received prefix");
    const std::array excess{std::byte{3}, std::byte{4}};
    Check(
        sender->WriteAllFor(excess, sent, 0ms) == Progress::READY && sent == excess.size(),
        "Could not write the remainder");
    sender->Finish();
    RunUntil(
        client,
        &server,
        [&] {
            try {
                Check(
                    receiver->ReadToEndFor(body, 3, 0ms) == Progress::PENDING,
                    "Oversized stream unexpectedly completed");
            } catch (const std::length_error&) {
                Check(
                    body.size() == 3 && body.back() == std::byte{3},
                    "Oversized stream changed the bounded buffer");
                return true;
            }
            return false;
        },
        "Reject an oversized receive");
}

/**
 * @brief Checks that aborting a connection without a FIN is a receive failure.
 */
void TestTruncatedStream() {
    Endpoint server({"127.0.0.1", 0, {std::string(kProtocol)}});
    Endpoint client({"127.0.0.1", 0, {}});
    auto     outgoing =
        client.Connect(PeerAddress{server.Id(), "127.0.0.1", server.LocalPort()}, kProtocol);
    auto incoming = AcceptConnection(client, server, outgoing);
    auto sender   = outgoing.OpenStream(true);
    Check(sender.has_value(), "Could not open the truncated stream");

    const std::array payload{std::byte{1}};
    std::size_t      size = 0;
    Check(
        sender->WriteAllFor(payload, size, 0ms) == Progress::READY,
        "Could not write before aborting");
    std::optional<Stream>    receiver;
    std::array<std::byte, 8> buffer{};
    RunUntil(
        client,
        &server,
        [&] {
            if (!receiver) {
                receiver = incoming.AcceptStream();
            }
            return receiver && receiver->Read(buffer, size) == Progress::READY;
        },
        "Read before peer abort");
    outgoing.Abort(42);
    RunUntil(
        client,
        &server,
        [&] {
            try {
                const auto result = receiver->Read(buffer, size);
                if (result == Progress::PENDING) {
                    return false;
                }
            } catch (const std::runtime_error&) {
                return true;
            }
            throw std::runtime_error("A connection abort was misreported as an orderly stream FIN");
        },
        "Observe peer abort without FIN");
}

/**
 * @brief Checks that an empty stream reaches FIN with a zero-byte receive limit.
 */
void TestEmptyStream() {
    Endpoint server({"127.0.0.1", 0, {std::string(kProtocol)}});
    Endpoint client({"127.0.0.1", 0, {}});
    auto     outgoing =
        client.Connect(PeerAddress{server.Id(), "127.0.0.1", server.LocalPort()}, kProtocol);
    auto incoming = AcceptConnection(client, server, outgoing);
    auto sender   = outgoing.OpenStream(true);
    Check(sender.has_value(), "Could not open an empty stream");
    sender->Finish();

    std::vector<std::byte> body;
    std::optional<Stream>  stream;
    RunUntil(
        client,
        &server,
        [&] {
            if (!stream) {
                stream = incoming.AcceptStream();
            }
            return stream && stream->ReadToEndFor(body, 0, 0ms) == Progress::END_OF_STREAM;
        },
        "Receive zero-byte stream");
    Check(body.empty(), "The empty stream received payload data");
}

/**
 * @brief Confirms that an unreachable destination does not poison a shared UDP socket.
 */
void TestUnreachablePeerIsolation() {
    Endpoint      server({"127.0.0.1", 0, {std::string(kProtocol)}});
    Endpoint      client({"127.0.0.1", 0, {}});
    std::uint16_t closedPort = 0;
    {
        const Endpoint reserved({"127.0.0.1", 0, {}});
        closedPort = reserved.LocalPort();
    }

    const PeerAddress unreachable{server.Id(), "127.0.0.1", closedPort};
    auto              pending = client.Connect(unreachable, kProtocol, 100ms);
    const PeerAddress live{server.Id(), "127.0.0.1", server.LocalPort()};
    auto              outgoing = client.Connect(live, kProtocol);
    auto              incoming = AcceptConnection(client, server, outgoing);
    Check(incoming.PeerId() == client.Id(), "Unreachable peer interrupted a live handshake");

    auto stream = outgoing.OpenStream(true);
    Check(stream.has_value(), "Unreachable peer interrupted stream creation");
    stream->Finish();
    std::optional<Stream>  reader;
    std::vector<std::byte> body;
    RunUntil(
        client,
        &server,
        [&] {
            if (!reader) {
                reader = incoming.AcceptStream();
            }
            return reader && reader->ReadToEndFor(body, 0, 0ms) == Progress::END_OF_STREAM;
        },
        "Transfer while an unreachable peer shares the socket");
}

/**
 * @brief Verifies that a failed bind reports a conflict and leaves the socket reusable.
 */
void TestBindConflict() {
    std::error_code error;
    EndpointOptions options{"127.0.0.1", 0, {}};
    {
        auto endpoint = Endpoint::Bind(error, options);
        Check(endpoint.has_value() && !error, "Initial bind failed");
        options.bind_port_  = endpoint->LocalPort();
        const auto conflict = Endpoint::Bind(error, options);
        Check(
            !conflict && error == std::errc::address_in_use,
            "A port conflict lost its socket error");
    }
    Check(Endpoint::Bind(error, options).has_value() && !error, "The UDP port was not reusable");
}

/**
 * @brief Verifies that synchronous waits and nonblocking operations can be stopped.
 */
void TestCancellation() {
    Endpoint server({"127.0.0.1", 0, {std::string(kProtocol)}});
    Check(!server.AcceptFor(5ms), "An idle endpoint did not time out");
    StopSource operation;
    auto       stopOperation = std::async(std::launch::async, [&] {
        std::this_thread::sleep_for(20ms);
        operation.request_stop();
    });
    const auto start         = std::chrono::steady_clock::now();
    CheckCanceled([&] { static_cast<void>(server.AcceptFor(5s, operation.get_token())); });
    stopOperation.get();
    Check(std::chrono::steady_clock::now() - start < 1s, "Canceled operation did not wake");
    Check(!server.AcceptFor(0ms), "Operation cancellation stopped the whole endpoint");

    auto stopEndpoint = std::async(std::launch::async, [&] {
        std::this_thread::sleep_for(20ms);
        server.RequestStop();
    });
    CheckCanceled([&] { static_cast<void>(server.AcceptFor(5s)); });
    stopEndpoint.get();
    CheckCanceled([&] { server.Poll(); });
    CheckCanceled([&] { static_cast<void>(server.Accept()); });
}

/**
 * @brief Checks that address-based asynchronous connect uses a monotonic timeout.
 */
void TestAsyncDeadline() {
    // Bind the peer socket without driving its events so the handshake stays pending.
    Endpoint        server({"127.0.0.1", 0, {std::string(kProtocol)}});
    std::error_code error;
    auto            client = Endpoint::Bind(error, {"127.0.0.1", 0, {}});
    Check(client.has_value() && !error, "Endpoint factory did not bind");
    const PeerAddress peer{server.Id(), "127.0.0.1", server.LocalPort()};
    auto              connection = client->Connect(peer, kProtocol, 15ms);
    const auto        start      = std::chrono::steady_clock::now();
    for (int attempt = 0; attempt < 2; ++attempt) {
        RunUntil(
            *client,
            nullptr,
            [&] {
                try {
                    Check(
                        connection.Handshake() == Progress::PENDING,
                        "Undriven peer unexpectedly connected");
                } catch (const std::system_error& failure) {
                    Check(
                        failure.code() == std::errc::timed_out,
                        "Incorrect handshake deadline error");
                    return true;
                }
                return false;
            },
            "Report async handshake timeout");
    }
    Check(std::chrono::steady_clock::now() - start < 1s, "Async handshake deadline was exceeded");
    Check(!client->ConnectFor(peer, kProtocol, 5ms), "Undriven peer ignored sync timeout");
}

/**
 * @brief Completes an outgoing nonblocking handshake through the convenience API.
 */
void TestAsyncAddress() {
    Endpoint          server({"127.0.0.1", 0, {std::string(kProtocol)}});
    Endpoint          client({"127.0.0.1", 0, {}});
    const PeerAddress peer{server.Id(), "127.0.0.1", server.LocalPort()};
    auto              outgoing = client.Connect(peer, kProtocol);
    auto              incoming = AcceptConnection(client, server, outgoing);
    Check(
        incoming.PeerId() == client.Id() && outgoing.PeerId() == peer.id_,
        "Address-based connect did not authenticate both peers");
}

/**
 * @brief Exercises overlapping handshakes and stream traffic on shared UDP sockets.
 */
void TestConcurrentConnections() {
    constexpr int           kPeers = 16;
    Endpoint                server({"127.0.0.1", 0, {std::string(kProtocol)}});
    Endpoint                client({"127.0.0.1", 0, {}});
    const PeerAddress       peer{server.Id(), "127.0.0.1", server.LocalPort()};
    std::vector<Connection> outgoing;
    std::vector<Connection> incoming;
    outgoing.reserve(kPeers);
    incoming.reserve(kPeers);
    for (int i = 0; i < kPeers; ++i) {
        outgoing.push_back(client.Connect(peer, kProtocol));
    }

    RunUntil(
        client,
        &server,
        [&] {
            while (auto connection = server.Accept()) {
                incoming.push_back(std::move(*connection));
            }
            bool ready = incoming.size() == kPeers;
            for (auto& connection : outgoing) {
                ready = (connection.Handshake() == Progress::READY) && ready;
            }
            for (auto& connection : incoming) {
                ready = (connection.Handshake() == Progress::READY) && ready;
            }
            return ready;
        },
        "Authenticate simultaneous shared-socket connections");

    // Send a unique byte over each connection and retain stream ownership through FIN.
    std::vector<Stream> senders;
    senders.reserve(kPeers);
    for (int i = 0; i < kPeers; ++i) {
        auto stream = outgoing[i].OpenStream(true);
        Check(stream.has_value(), "Could not open a concurrent stream");
        const std::array payload{static_cast<std::byte>(i)};
        std::size_t      written = 0;
        Check(
            stream->Write(payload, written) == Progress::READY && written == payload.size(),
            "Could not queue concurrent stream payload");
        stream->Finish();
        senders.push_back(std::move(*stream));
    }

    std::array<std::optional<Stream>, kPeers> readers;
    std::bitset<kPeers>                       received;
    std::bitset<kPeers>                       completed;
    RunUntil(
        client,
        &server,
        [&] {
            for (int i = 0; i < kPeers; ++i) {
                if (completed.test(i)) {
                    continue;
                }
                auto& reader = readers[i];
                if (!reader) {
                    reader = incoming[i].AcceptStream();
                }
                if (!reader) {
                    continue;
                }
                std::array<std::byte, 1> output{};
                std::size_t              size   = 0;
                const auto               result = reader->Read(output, size);
                if (result == Progress::END_OF_STREAM) {
                    completed.set(i);
                } else if (result == Progress::READY) {
                    const auto value = std::to_integer<unsigned int>(output[0]);
                    Check(
                        size == output.size() && value < kPeers && !received.test(value),
                        "Concurrent stream payload was lost, duplicated or corrupted");
                    received.set(value);
                }
            }
            return completed.all();
        },
        "Transfer and conclude concurrent streams");
    Check(received.all(), "Concurrent streams did not deliver every payload");
}

/**
 * @brief Verifies that Poll respects the earliest live handshake deadline.
 */
void TestScheduledDeadlines() {
    Endpoint          server({"127.0.0.1", 0, {std::string(kProtocol)}});
    Endpoint          client({"127.0.0.1", 0, {}});
    const PeerAddress peer{server.Id(), "127.0.0.1", server.LocalPort()};

    // Releasing or aborting a pending handle must remove its borrowed timer entry.
    {
        auto discarded = client.Connect(peer, kProtocol, 0ms);
    }
    auto aborted = client.Connect(peer, kProtocol, 0ms);
    aborted.Abort();
    auto slow = client.Connect(peer, kProtocol, 700ms);
    auto fast = client.Connect(peer, kProtocol, 30ms);

    // Keep the destination idle and let one long endpoint poll service the short deadline.
    const auto start = std::chrono::steady_clock::now();
    for (;;) {
        client.Poll(1s);
        Check(
            std::chrono::steady_clock::now() - start < 500ms,
            "Endpoint poll ignored the earliest handshake deadline");
        try {
            Check(fast.Handshake() == Progress::PENDING, "Idle peer unexpectedly connected");
        } catch (const std::system_error& error) {
            Check(error.code() == std::errc::timed_out, "Handshake did not report timed_out");
            Check(slow.Handshake() == Progress::PENDING, "Longer handshake was expired too soon");
            break;
        }
    }
}

/**
 * @brief Writes a complete message, finishes the send half and checks the response.
 * @param endpoint Local event-loop endpoint.
 * @param stream Bidirectional echo stream.
 * @param server True when reading before writing the response.
 */
void Echo(Endpoint& endpoint, Stream& stream, bool server) {
    const auto expected = std::as_bytes(std::span(kInteropMessage));
    std::array<std::byte, kInteropMessage.size() + 1> buffer{};
    std::size_t                                       sent     = 0;
    std::size_t                                       received = 0;
    bool                                              eof      = false;
    RunUntil(
        endpoint,
        nullptr,
        [&] {
            if ((!server || eof) && sent < expected.size()) {
                std::size_t count = 0;
                if (stream.Write(expected.subspan(sent), count) == Progress::READY) {
                    sent += count;
                    if (sent == expected.size()) {
                        stream.Finish();
                    }
                }
            }
            if (!eof) {
                std::size_t count = 0;
                eof               = stream.Read(std::span(buffer).subspan(received), count) ==
                      Progress::END_OF_STREAM;
                received += count;
                Check(received <= expected.size(), "Interop peer sent excess data");
            }
            return eof && sent == expected.size();
        },
        "Exchange interop payload");
    Check(
        received == expected.size() && std::equal(expected.begin(), expected.end(), buffer.begin()),
        "Interop payload mismatch");
}

/**
 * @brief Runs the C++ side of the external iroh interoperability check.
 * @param argc Number of executable arguments.
 * @param argv Argument vector with server or client and optional peer ID and port.
 */
void RunInterop(int argc, char** argv) {
    const bool                server = std::string_view(argv[1]) == "server";
    Endpoint                  endpoint({"127.0.0.1", 0, {std::string(kInteropProtocol)}});
    std::optional<Connection> connection;
    if (server) {
        std::cout << endpoint.Id().ToString() << ' ' << endpoint.LocalPort() << std::endl;
    } else {
        Check(argc == 4, "Expected client ID and port");
        const auto id   = EndpointId::Parse(argv[2]);
        const auto port = std::stoul(argv[3]);
        Check(id && port > 0 && port <= 65535, "Invalid interop peer address");
        connection =
            endpoint.Connect(*id, "127.0.0.1", static_cast<std::uint16_t>(port), kInteropProtocol);
    }
    RunUntil(
        endpoint,
        nullptr,
        [&] {
            if (!connection) {
                connection = endpoint.Accept();
            }
            return connection && connection->Handshake() == Progress::READY;
        },
        "Authenticate interop peer");
    std::optional<Stream> stream;
    RunUntil(
        endpoint,
        nullptr,
        [&] {
            stream = server ? connection->AcceptStream() : connection->OpenStream();
            return stream.has_value();
        },
        "Obtain interop stream");
    Echo(endpoint, *stream, server);
    RunUntil(
        endpoint,
        nullptr,
        [&] { return connection->Close() == Progress::READY; },
        "Close interop connection");
}

}  // namespace

/**
 * @brief Runs the direct test suite or one side of the external interop test.
 * @param argc Number of arguments.
 * @param argv Executable arguments.
 * @return Zero on success, or one after a test failure.
 */
int main(int argc, char** argv) {
    try {
        if (!Endpoint::IsSupported()) {
            std::cout << "Direct tests skipped because native QUIC is unavailable\n";
            return 0;
        }
        if (argc > 1) {
            RunInterop(argc, argv);
            return 0;
        }
        TestEndpointId();
        TestDirect("127.0.0.1");
        /*
         * An IPv4-only SDK must keep all IPv4 functionality and explain the missing family.
         */
        std::error_code error;
        const bool      ipv6 = Endpoint::Bind(error, {"::1", 0, {}}).has_value();
        if (ipv6) {
            TestDirect("::1");
        } else {
            Check(error == std::errc::operation_not_supported, "Unexpected IPv6 bind error");
            std::cout << "IPv6 unavailable on this target\n";
        }
        TestRejection(true);
        TestRejection(false);
        TestSynchronous();
        TestBoundedRead();
        TestTruncatedStream();
        TestEmptyStream();
        TestUnreachablePeerIsolation();
        TestBindConflict();
        TestCancellation();
        TestAsyncDeadline();
        TestAsyncAddress();
        TestConcurrentConnections();
        TestScheduledDeadlines();
        std::cout << "QUIC direct, synchronous I/O and cancellation tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
